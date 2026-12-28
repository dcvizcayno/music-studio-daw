#include "ProjectFile.h"

#include "ArticulationMapFile.h"
#include "DrummerFile.h"

#include <ms/model/Files.h>
#include <ms/model/TrackGroups.h>

#include <ms/model/Arrangements.h>
#include <ms/model/Launch.h>
#include <ms/model/Roles.h>
#include <ms/model/Scales.h>

#include <ms/model/Controls.h>
#include <ms/model/Groove.h>

#include <ms/model/Harmony.h>
#include <ms/model/Lyrics.h>
#include <ms/model/Patterns.h>
#include <ms/model/Takes.h>

#include <functional>
#include <map>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <set>

namespace ms::app
{
    namespace
    {
        using juce::var;

        var obj() { return var (new juce::DynamicObject()); }
        bool isNumber (const var& v) { return v.isDouble() || v.isInt() || v.isInt64(); }
        void set (var& o, const char* key, const var& v) { o.getDynamicObject()->setProperty (key, v); }
        juce::String idText (model::Id id) { return juce::String (static_cast<juce::int64> (id)); }
        model::Id idFrom (const var& v) { return static_cast<model::Id> (v.toString().getLargeIntValue()); }
        juce::String colourText (std::uint32_t c) { return juce::String::toHexString (static_cast<int> (c)).paddedLeft ('0', 8); }
        std::uint32_t colourFrom (const var& v, std::uint32_t fallback)
        {
            const auto s = v.toString();
            return s.isEmpty() ? fallback : static_cast<std::uint32_t> (s.getHexValue64());
        }
        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
        std::string str (const var& v) { return v.toString().toStdString(); }

        /** A plugin's saved state: base64 text, at most 64 MB of data. Anything else is
            dropped (the plugin then starts with its defaults). */
        std::string pluginState (const var& v)
        {
            if (! v.isString())
                return {};
            auto text = str (v);
            constexpr size_t maxChars = 64u * 1024 * 1024 / 3 * 4 + 4;
            const auto valid = text.size() <= maxChars
                && std::all_of (text.begin(), text.end(), [] (char c)
                   { return std::isalnum (static_cast<unsigned char> (c)) || c == '+' || c == '/' || c == '='; });
            return valid ? text : std::string();
        }

        /** A built-in effect's saved state: printable ASCII text (e.g. versioned
            Mr Denoise noise profile), at most 64 KB. Anything else is dropped. */
        std::string builtInState (const var& v)
        {
            if (! v.isString())
                return {};
            auto text = str (v);
            constexpr size_t maxChars = 64u * 1024;
            const auto valid = text.size() <= maxChars
                && std::all_of (text.begin(), text.end(), [] (char c)
                   {
                       const auto u = static_cast<unsigned char> (c);
                       return u >= 0x20 && u <= 0x7e;
                   });
            return valid ? text : std::string();
        }

        /** Retired built-in effect opaque state: preserved verbatim up to 64 MB so legacy projects
            never lose rack/state bytes on save-as and reopen. */
        std::string retiredOpaqueState (const var& v)
        {
            if (! v.isString())
                return {};
            auto text = str (v);
            constexpr size_t maxChars = 64u * 1024 * 1024;
            return text.size() <= maxChars ? text : std::string();
        }

        bool isKnownEffectField (const std::string& key) noexcept
        {
            return key == "type" || key == "plugin" || key == "pluginState" || key == "bypassed"
                || key == "window" || key == "windowScale" || key == "irPathA" || key == "irPathB"
                || key == "sidechain" || key == "keyRole" || key == "params";
        }

        void loadUnknownEffectFields (const var& ev, std::map<std::string, std::string>& out)
        {
            auto* dyn = ev.getDynamicObject();
            if (dyn == nullptr)
                return;
            constexpr int maxUnknownKeys = 64;
            constexpr size_t maxFieldBytes = 1024u * 1024u;
            int kept = 0;
            for (const auto& prop : dyn->getProperties())
            {
                const auto key = prop.name.toString().toStdString();
                if (key.empty() || isKnownEffectField (key))
                    continue;
                if (++kept > maxUnknownKeys)
                    break;
                auto wrapper = obj();
                set (wrapper, "v", prop.value);
                const auto encoded = juce::JSON::toString (wrapper, true).toStdString();
                if (encoded.size() <= maxFieldBytes)
                    out[key] = encoded;
            }
        }

        void writeUnknownEffectFields (var& eo, const std::map<std::string, std::string>& fields)
        {
            for (const auto& [key, encoded] : fields)
            {
                if (key.empty() || isKnownEffectField (key))
                    continue;
                var wrapper;
                if (juce::JSON::parse (juce::String::fromUTF8 (encoded.c_str()), wrapper).wasOk()
                    && wrapper.isObject() && wrapper.hasProperty ("v"))
                {
                    set (eo, key.c_str(), wrapper["v"]);
                }
            }
        }

        double num (const var& v, double fallback) { return v.isVoid() ? fallback : static_cast<double> (v); }
        bool flag (const var& v, bool fallback) { return v.isVoid() ? fallback : static_cast<bool> (v); }

        // Mixer channels -------------------------------------------------------------------
        /** One channel as JSON. Without routing it is a channel state (ADR-0069): what the
            channel sounds like, but not where it goes or what keys its effects. */
        var channelToVar (const model::MixerChannel& m, bool routing)
        {
            auto o = obj();
            set (o, "name", utf8 (m.name));
            set (o, "volume", m.volume);
            set (o, "pan", m.pan);
            if (routing)
            {
                set (o, "muted", m.muted);
                set (o, "solo", m.solo);
            }
            if (m.mono) set (o, "mono", true);
            // FL-style channel controls (ADR-0069): written only when they differ from rest.
            if (! m.effectsOn) set (o, "effectsOn", false);
            if (! m.eq.isDefault())
            {
                auto eq = obj();
                set (eq, "lowFreq", m.eq.lowFreq);
                set (eq, "lowGain", m.eq.lowGain);
                set (eq, "midFreq", m.eq.midFreq);
                set (eq, "midGain", m.eq.midGain);
                set (eq, "midWidth", m.eq.midWidth);
                set (eq, "highFreq", m.eq.highFreq);
                set (eq, "highGain", m.eq.highGain);
                set (o, "eq", eq);
            }
            if (m.invertPolarity) set (o, "invertPolarity", true);
            if (m.separation != 0.0f) set (o, "separation", m.separation);
            if (m.swapSides) set (o, "swapSides", true);
            if (m.delayMs != 0.0f) set (o, "delayMs", m.delayMs);
            if (! m.role.empty()) set (o, "role", utf8 (m.role));
            if (m.stageDepth >= 0.0f) set (o, "stageDepth", static_cast<double> (m.stageDepth));
            if (routing)
            {
                if (m.dock != model::MixerDock::middle) set (o, "dock", model::mixerDockName (m.dock));
                if (m.directOut != 0) set (o, "directOut", m.directOut);
                const bool hasPlacedLayout = m.routingLayout.placed && std::isfinite (m.routingLayout.x) && std::isfinite (m.routingLayout.y);
                const float legacyX = hasPlacedLayout ? m.routingLayout.x : m.graphX;
                const float legacyY = hasPlacedLayout ? m.routingLayout.y : m.graphY;
                if (legacyX >= 0.0f && legacyY >= 0.0f && std::isfinite (legacyX) && std::isfinite (legacyY))
                    set (o, "graph", juce::Array<var> { var (legacyX), var (legacyY) });
                if (! m.routingLayout.isDefault())
                {
                    auto gl = obj();
                    if (m.routingLayout.layoutKey != 0)
                        set (gl, "key", idText (m.routingLayout.layoutKey));
                    if (m.routingLayout.placed && std::isfinite (m.routingLayout.x) && std::isfinite (m.routingLayout.y))
                    {
                        set (gl, "placed", true);
                        set (gl, "x", static_cast<double> (m.routingLayout.x));
                        set (gl, "y", static_cast<double> (m.routingLayout.y));
                    }
                    if (m.routingLayout.manualPin) set (gl, "manualPin", true);
                    if (m.routingLayout.locked) set (gl, "locked", true);
                    if (! m.routingLayout.visualGroupId.empty()) set (gl, "group", utf8 (m.routingLayout.visualGroupId));
                    set (o, "graphLayout", gl);
                }
                set (o, "output", m.output);
                // What the app made this channel from (ADR-0215): the song's, not the sound's.
                if (! m.factoryId.empty()) set (o, "factoryId", utf8 (m.factoryId));
                if (! m.factoryChain.empty())
                {
                    auto chain = obj();
                    set (chain, "id", utf8 (m.factoryChain.chainId));
                    if (! m.factoryChain.variantId.empty()) set (chain, "variant", utf8 (m.factoryChain.variantId));
                    set (chain, "revision", m.factoryChain.revision);
                    set (o, "factoryChain", chain);
                }
            }
            juce::Array<var> effects;
            for (const auto& e : m.effects)
            {
                auto eo = obj();
                set (eo, "type", utf8 (e.type));
                if (e.isPlugin())
                    set (eo, "plugin", utf8 (e.pluginPath));
                if (! e.pluginState.empty())
                    set (eo, "pluginState", utf8 (e.pluginState));
                if (e.bypassed)
                    set (eo, "bypassed", true);
                if (e.windowX >= 0 && e.windowY >= 0)
                {
                    juce::Array<var> at { e.windowX, e.windowY };   // editor window position (ADR-0088)
                    set (eo, "window", at);
                }
                if (e.windowScale > 0.0f && std::isfinite (e.windowScale))
                    set (eo, "windowScale", std::clamp (e.windowScale, 0.5f, 2.0f));
                if (! e.irPathA.empty())
                    set (eo, "irPathA", utf8 (e.irPathA));
                if (! e.irPathB.empty())
                    set (eo, "irPathB", utf8 (e.irPathB));
                if (routing && e.sidechain > 0)
                    set (eo, "sidechain", e.sidechain);
                if (! e.keyRole.empty())
                    set (eo, "keyRole", utf8 (e.keyRole));   // ADR-0215
                auto params = obj();
                for (const auto& [id, value] : e.params)
                    set (params, id.c_str(), value);
                set (eo, "params", params);
                writeUnknownEffectFields (eo, e.unknownFieldsJson);
                effects.add (eo);
            }
            set (o, "effects", effects);
            if (routing)
            {
                juce::Array<var> sends;
                for (const auto& sd : m.sends)
                {
                    auto so = obj();
                    set (so, "target", sd.target);
                    set (so, "level", sd.level);
                    if (sd.preFader)
                        set (so, "preFader", true);
                    if (sd.muted)
                        set (so, "muted", true);
                    if (sd.inverted)
                        set (so, "inverted", true);
                    sends.add (so);
                }
                set (o, "sends", sends);
            }
            return o;
        }

        float finite (double v, double fallback) { return static_cast<float> (std::isfinite (v) ? v : fallback); }

        /** SC-02: effect parameter maps read from a song are untrusted. At most 1024 numeric keys are kept, and a value
            must be finite with |d| <= 1e30 (so the float cast can never overflow to Inf). Anything else is dropped and
            the effect falls back to its default for that key. */
        template <typename ParamMap>
        void loadEffectParams (const var& paramsVar, ParamMap& out)
        {
            constexpr int maxEffectParamKeys = 1024;
            constexpr double maxEffectParamMagnitude = 1.0e30;
            auto* params = paramsVar.getDynamicObject();
            if (params == nullptr)
                return;
            int seen = 0;
            for (const auto& prop : params->getProperties())
            {
                if (++seen > maxEffectParamKeys)
                    break;
                if (! (prop.value.isDouble() || prop.value.isInt() || prop.value.isInt64()))
                    continue;
                const auto d = static_cast<double> (prop.value);
                if (! std::isfinite (d) || std::abs (d) > maxEffectParamMagnitude)
                    continue;
                out[prop.name.toString().toStdString()] = static_cast<float> (d);
            }
        }

        /** A factory id from a song file, which is untrusted: short, plain characters, else empty. */
        std::string factoryIdFrom (const var& v)
        {
            if (! v.isString())
                return {};
            const auto id = v.toString();
            const bool plain = id.length() <= 64
                && id.containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:_-");
            return plain ? id.toStdString() : std::string();
        }

        /** The reverse of channelToVar(). Effect ids are left for the caller to give. */
        model::MixerChannel channelFromVar (const var& v, bool routing)
        {
            model::MixerChannel m;
            m.name = str (v["name"]);
            m.volume = finite (juce::jlimit (0.0, 2.0, num (v["volume"], 0.8)), 0.8);
            m.pan = finite (juce::jlimit (-1.0, 1.0, num (v["pan"], 0.0)), 0.0);
            m.mono = flag (v["mono"], false);
            m.effectsOn = flag (v["effectsOn"], true);
            if (const auto& eq = v["eq"]; eq.isObject())
            {
                model::ChannelEq d;
                m.eq.lowFreq = finite (num (eq["lowFreq"], d.lowFreq), d.lowFreq);
                m.eq.lowGain = finite (num (eq["lowGain"], 0.0), 0.0);
                m.eq.midFreq = finite (num (eq["midFreq"], d.midFreq), d.midFreq);
                m.eq.midGain = finite (num (eq["midGain"], 0.0), 0.0);
                m.eq.midWidth = finite (num (eq["midWidth"], d.midWidth), d.midWidth);
                m.eq.highFreq = finite (num (eq["highFreq"], d.highFreq), d.highFreq);
                m.eq.highGain = finite (num (eq["highGain"], 0.0), 0.0);
                m.eq.clamp();
            }
            m.invertPolarity = flag (v["invertPolarity"], false);
            m.separation = finite (juce::jlimit (-1.0, 1.0, num (v["separation"], 0.0)), 0.0);
            m.swapSides = flag (v["swapSides"], false);
            if (const auto role = str (v["role"]); model::roles::fromId (role))
                m.role = role;   // unknown roles (from a newer version) fall back to a guess
            if (v.hasProperty ("stageDepth"))
                m.stageDepth = static_cast<float> (finite (juce::jlimit (0.0, 1.0, num (v["stageDepth"], 0.0)), 0.0));
            m.delayMs = finite (juce::jlimit (0.0, static_cast<double> (model::MixerChannel::maxDelayMs), num (v["delayMs"], 0.0)), 0.0);
            if (routing)
            {
                m.muted = flag (v["muted"], false);
                m.solo = flag (v["solo"], false);
                m.factoryId = factoryIdFrom (v["factoryId"]);
                if (flag (v["autoName"], false))
                    m.autoName = m.name;
                if (const auto& chain = v["factoryChain"]; chain.isObject())
                    if (auto id = factoryIdFrom (chain["id"]); ! id.empty())
                    {
                        m.factoryChain.chainId = std::move (id);
                        m.factoryChain.variantId = factoryIdFrom (chain["variant"]);
                        const auto revision = isNumber (chain["revision"]) ? static_cast<double> (chain["revision"]) : 0.0;
                        m.factoryChain.revision = std::isfinite (revision) ? static_cast<int> (juce::jlimit (0.0, 1.0e6, revision)) : 0;
                    }
                m.dock = model::mixerDockFromName (str (v["dock"]));
                m.directOut = juce::jlimit (-1, 32, static_cast<int> (num (v["directOut"], 0.0)));
                if (const auto* g = v["graph"].getArray(); g != nullptr && g->size() == 2 && isNumber ((*g)[0]) && isNumber ((*g)[1]))
                {
                    const auto gx = static_cast<double> ((*g)[0]);
                    const auto gy = static_cast<double> ((*g)[1]);
                    if (std::isfinite (gx) && std::isfinite (gy))
                    {
                        m.graphX = static_cast<float> (juce::jlimit (0.0, 100000.0, gx));
                        m.graphY = static_cast<float> (juce::jlimit (0.0, 100000.0, gy));
                        m.routingLayout.placed = true;
                        m.routingLayout.x = static_cast<float> (juce::jlimit (-100000.0, 100000.0, gx));
                        m.routingLayout.y = static_cast<float> (juce::jlimit (-100000.0, 100000.0, gy));
                        m.routingLayout.manualPin = true;
                    }
                }
                if (const auto& gl = v["graphLayout"]; gl.isObject())
                {
                    m.routingLayout.layoutKey = idFrom (gl["key"]);
                    const bool placed = flag (gl["placed"], false);
                    if (placed && isNumber (gl["x"]) && isNumber (gl["y"]))
                    {
                        const auto x = static_cast<double> (gl["x"]);
                        const auto y = static_cast<double> (gl["y"]);
                        if (std::isfinite (x) && std::isfinite (y))
                        {
                            m.routingLayout.placed = true;
                            m.routingLayout.x = static_cast<float> (juce::jlimit (-100000.0, 100000.0, x));
                            m.routingLayout.y = static_cast<float> (juce::jlimit (-100000.0, 100000.0, y));
                            m.graphX = m.routingLayout.x >= 0.0f ? m.routingLayout.x : -1.0f;
                            m.graphY = m.routingLayout.y >= 0.0f ? m.routingLayout.y : -1.0f;
                        }
                    }
                    else if (gl.hasProperty ("placed") && ! placed)
                    {
                        m.routingLayout.placed = false;
                        m.routingLayout.x = 0.0f;
                        m.routingLayout.y = 0.0f;
                        m.graphX = -1.0f;
                        m.graphY = -1.0f;
                    }
                    m.routingLayout.manualPin = flag (gl["manualPin"], m.routingLayout.manualPin);
                    m.routingLayout.locked = flag (gl["locked"], false);
                    m.routingLayout.visualGroupId = str (gl["group"]).substr (0, 64);
                }
                m.output = static_cast<int> (num (v["output"], 0.0));
                if (const auto* inserts = v["inserts"].getArray())   // version 1: plugin paths only
                    for (const auto& path : *inserts)
                    {
                        model::Effect e;
                        e.type = "plugin";
                        e.pluginPath = str (path);
                        m.effects.push_back (std::move (e));
                    }
            }
            if (const auto* effects = v["effects"].getArray())
                for (const auto& ev : *effects)
                {
                    model::Effect e;
                    e.type = str (ev["type"]);
                    if (e.type.empty())
                        continue;
                    e.pluginPath = str (ev["plugin"]);
                    if (ev.hasProperty ("pluginState"))
                        e.pluginState = e.isPlugin() ? pluginState (ev["pluginState"])
                                      : e.isRetiredNative() ? retiredOpaqueState (ev["pluginState"])
                                                            : builtInState (ev["pluginState"]);
                    e.bypassed = flag (ev["bypassed"], false);
                    if (const auto* at = ev["window"].getArray(); at != nullptr && at->size() == 2 && isNumber ((*at)[0]) && isNumber ((*at)[1]))
                    {
                        e.windowX = std::clamp (static_cast<int> (static_cast<double> ((*at)[0])), 0, 30000);
                        e.windowY = std::clamp (static_cast<int> (static_cast<double> ((*at)[1])), 0, 30000);
                    }
                    if (ev.hasProperty ("windowScale") && isNumber (ev["windowScale"]))
                    {
                        const auto sc = static_cast<double> (ev["windowScale"]);
                        if (std::isfinite (sc) && sc > 0.0)
                            e.windowScale = static_cast<float> (std::clamp (sc, 0.5, 2.0));
                    }
                    e.irPathA = str (ev["irPathA"]);
                    e.irPathB = str (ev["irPathB"]);
                    e.sidechain = routing ? static_cast<int> (num (ev["sidechain"], -1.0)) : -1;
                    if (auto keyRole = str (ev["keyRole"]); model::roles::fromId (keyRole))
                        e.keyRole = std::move (keyRole);
                    loadEffectParams (ev["params"], e.params);
                    loadUnknownEffectFields (ev, e.unknownFieldsJson);
                    // Safety (ADR-0141): Mr Denoise noise-only audition and live learn capture always reset OFF on session reopen.
                    if (e.type == "mrDenoise")
                    {
                        e.params["noiseOnly"] = 0.0f;
                        e.params["learn"] = 0.0f;
                    }
                    // Legacy compatibility (VP13): pre-PitchTune Mr AutoPitch inserts stay in Manual until explicitly linked.
                    if (e.type == "mrAutoPitch" && e.params.find ("followSongKey") == e.params.end())
                        e.params["followSongKey"] = 0.0f;
                    m.effects.push_back (std::move (e));
                }
            if (static_cast<int> (m.effects.size()) > model::MixerChannel::maxEffects)
                m.effects.resize (static_cast<size_t> (model::MixerChannel::maxEffects));
            if (routing)
                if (const auto* sends = v["sends"].getArray())
                    for (const auto& sv : *sends)
                        if (static_cast<int> (m.sends.size()) < model::MixerChannel::maxSends)
                            m.sends.push_back ({ static_cast<int> (num (sv["target"], 0.0)),
                                                 static_cast<float> (juce::jlimit (0.0, static_cast<double> (model::Send::maxLevel), num (sv["level"], 0.5))),
                                                 flag (sv["preFader"], false), flag (sv["muted"], false), flag (sv["inverted"], false) });
            return m;
        }
    }

    juce::var chordToVar (const model::ChordSymbol& c)
    {
        auto co = obj();
        set (co, "beat", c.beat);
        set (co, "length", c.lengthBeats);
        set (co, "degree", c.degree);
        if (c.shift != 0)          set (co, "shift", c.shift);
        if (c.borrow != 0)         set (co, "borrow", c.borrow);
        if (c.quality != 0)        set (co, "quality", c.quality);
        if (c.notes != 3)          set (co, "notes", c.notes);
        if (c.shape != 0)          set (co, "shape", static_cast<int> (c.shape));
        if (c.inversion != -1)     set (co, "inversion", c.inversion);
        if (c.bass >= 0)           set (co, "bass", c.bass);
        if (c.secondaryOf >= 0)    set (co, "secondaryOf", c.secondaryOf);
        if (c.voicing != 0)        set (co, "voicing", c.voicing);
        return co;
    }

    model::ChordSymbol chordFromVar (const juce::var& v)
    {
        model::ChordSymbol c;
        const auto whole = [&v] (const char* name, int fallback, int lo, int hi)
        {
            const auto x = static_cast<int> (num (v[name], fallback));
            return x < lo || x > hi ? fallback : x;
        };
        const auto beat = num (v["beat"], 0.0);
        const auto length = num (v["length"], 4.0);
        c.beat = std::isfinite (beat) ? beat : 0.0;
        c.lengthBeats = std::isfinite (length) && length > 0.0 ? length : 4.0;
        c.degree = whole ("degree", 0, 0, 6);
        c.shift = whole ("shift", 0, -1, 1);
        c.borrow = whole ("borrow", 0, 0, model::harmony::borrowCount - 1);
        c.quality = whole ("quality", 0, 0, model::harmony::qualityCount - 1);
        c.notes = whole ("notes", 3, 3, 7);
        c.shape = static_cast<std::uint16_t> (whole ("shape", 0, 0, model::harmony::allShapes));
        c.inversion = whole ("inversion", -1, -1, 3);
        c.bass = whole ("bass", -1, -1, 11);
        c.secondaryOf = whole ("secondaryOf", -1, -1, 6);
        if (c.secondaryOf == 0)
            c.secondaryOf = -1;
        c.voicing = whole ("voicing", 0, 0, model::harmony::spreadCount - 1);
        return c;
    }

    namespace
    {
        /** Shapes of automation segments (ADR-0222) as [point index, name] pairs beside the points,
            so an older version still reads every point and plays plain curves. */
        void writeShapes (juce::var& o, const std::vector<model::AutomationPoint>& points)
        {
            juce::Array<var> shapes;
            for (size_t i = 0; i < points.size(); ++i)
                if (points[i].shape != model::AutomationShape::curve)
                    shapes.add (juce::Array<var> { var (static_cast<int> (i)), var (model::automationShapeName (points[i].shape)) });
            if (! shapes.isEmpty())
                set (o, "shapes", shapes);
        }

        void readShapes (const juce::var& v, std::vector<model::AutomationPoint>& points)
        {
            if (const auto* arr = v["shapes"].getArray())
                for (const auto& item : *arr)
                    if (const auto* pair = item.getArray(); pair != nullptr && pair->size() == 2 && isNumber ((*pair)[0]))
                        if (const auto i = static_cast<int> ((*pair)[0]); i >= 0 && i < static_cast<int> (points.size()))
                            points[static_cast<size_t> (i)].shape = model::automationShapeFromName ((*pair)[1].toString().toStdString());
        }
    }

    int songFormatVersionFor (const model::Project& p) noexcept
    {
        const bool factory = std::any_of (p.mixer.begin(), p.mixer.end(), [] (const auto& m)
        {
            // An older build does not know the roles added in ADR-0215 and would drop them.
            const auto role = model::roles::fromId (m.role);
            const bool keyed = std::any_of (m.effects.begin(), m.effects.end(), [] (const auto& e) { return ! e.keyRole.empty(); });
            return ! m.factoryId.empty() || ! m.factoryChain.empty() || keyed
                || (role && model::roles::info (*role).parent != model::roles::Role::none);
        });
        return factory ? 4 : 3;
    }

    juce::String projectToJson (const model::Project& p, const juce::var& extras)
    {
        auto root = obj();
        set (root, "format", "music-studio-song");
        set (root, "version", songFormatVersionFor (p));
        set (root, "nextId", idText (p.peekNextId()));
        set (root, "bpm", p.bpm);
        set (root, "timeSignature", juce::String (p.timeSigNumerator) + "/" + juce::String (p.timeSigDenominator));
        if (p.swing > 0.0)
            set (root, "swing", p.swing);   // ADR-0075
        if (p.panLaw != model::PanLaw::linear0dB)
            set (root, "panLaw", model::panLawName (p.panLaw));   // ADR-0128
        if (p.roleRules != model::RoleRules::original)
            set (root, "roleRules", static_cast<int> (p.roleRules));   // ADR-0215
        set (root, "loopEnabled", p.loopEnabled);
        set (root, "loopStart", p.loopStartBeat);
        set (root, "loopEnd", p.loopEndBeat);

        if (const auto info = model::sanitised (p.info); ! info.empty())
        {
            auto io = obj();
            for (const auto& spec : model::songFields())
                if (! info[spec.field].empty())
                    set (io, spec.jsonKey, utf8 (info[spec.field]));
            set (root, "songInfo", io);
        }

        juce::Array<var> instruments;
        for (const auto& i : p.instruments)
        {
            auto o = obj();
            set (o, "id", idText (i.id));
            set (o, "name", utf8 (i.name));
            set (o, "kind", model::toString (i.kind));
            set (o, "plugin", utf8 (i.pluginPath));
            if (! i.pluginState.empty())
                set (o, "pluginState", utf8 (i.pluginState));
            set (o, "preset", utf8 (i.preset));
            if (! i.tabTuning.empty())
            {
                set (o, "tabTuning", utf8 (i.tabTuning));
                if (i.tabCapo != 0)
                    set (o, "tabCapo", i.tabCapo);
            }
            if (i.kind == model::InstrumentKind::synth && i.synth)
            {
                // Studio Synth (ADR-0081): every parameter by id, so a song keeps its sound when presets change.
                auto so = obj();
                for (const auto& param : model::synth::params())
                    set (so, param.id, static_cast<double> (model::synth::get (*i.synth, param)));
                set (o, "synth", so);
            }
            if (i.kind == model::InstrumentKind::soundfont)
            {
                set (o, "bank", i.bank);
                set (o, "program", i.program);
                if (! i.soundFont.empty())
                    set (o, "soundFont", utf8 (i.soundFont));
            }
            if (i.kind == model::InstrumentKind::plucked)
            {
                const auto& pl = i.plucked;
                auto po = obj();
                set (po, "excitationPosition", pl.excitationPosition);
                set (po, "damping", pl.damping);
                set (po, "velocityResponse", pl.velocityResponse);
                set (po, "tuningCents", pl.tuningCents);
                set (po, "release", pl.release);
                set (po, "bodyResonance", pl.bodyResonance);
                set (o, "plucked", po);
            }
            if (i.kind == model::InstrumentKind::mrInstrument && i.mrInstrument)
            {
                const auto& m = *i.mrInstrument;
                auto mo = obj();
                // Restore unknown future fields first so known keys always stay canonical.
                if (! m.unknownFieldsJson.empty())
                {
                    if (const auto parsed = juce::JSON::parse (utf8 (m.unknownFieldsJson)); auto* uo = parsed.getDynamicObject())
                        for (const auto& prop : uo->getProperties())
                            mo.getDynamicObject()->setProperty (prop.name, prop.value);
                }
                set (mo, "schemaVersion", m.schemaVersion);
                set (mo, "familyId", utf8 (m.familyId));
                set (mo, "patchId", utf8 (m.patchId));
                if (! m.contentRevision.empty()) set (mo, "contentRevision", utf8 (m.contentRevision));
                if (! m.contentHash.empty())     set (mo, "contentHash", utf8 (m.contentHash));
                set (mo, "quality", model::instruments::qualityId (m.quality));
                juce::Array<var> mArr, aArr, bArr;
                for (int k = 0; k < model::instruments::macroCount; ++k)
                {
                    mArr.add (static_cast<double> (m.macros[static_cast<size_t> (k)]));
                    aArr.add (static_cast<double> (m.bankA[static_cast<size_t> (k)]));
                    bArr.add (static_cast<double> (m.bankB[static_cast<size_t> (k)]));
                }
                set (mo, "macros", mArr);
                set (mo, "bankA", aArr);
                set (mo, "bankB", bArr);
                if (m.bankBActive)     set (mo, "bankBActive", true);
                if (m.lockPitch)       set (mo, "lockPitch", true);
                if (m.lockFilter)      set (mo, "lockFilter", true);
                if (m.lockEnvelopes)   set (mo, "lockEnvelopes", true);
                if (m.lockFx)          set (mo, "lockFx", true);
                if (m.transposeSemitones != 0) set (mo, "transposeSemitones", m.transposeSemitones);
                if (m.tuneCents != 0.0f)       set (mo, "tuneCents", static_cast<double> (m.tuneCents));
                set (mo, "ampAttack", static_cast<double> (m.ampAttack));
                set (mo, "ampHold", static_cast<double> (m.ampHold));
                set (mo, "ampDecay", static_cast<double> (m.ampDecay));
                set (mo, "ampSustain", static_cast<double> (m.ampSustain));
                set (mo, "ampRelease", static_cast<double> (m.ampRelease));
                set (mo, "fltAttack", static_cast<double> (m.fltAttack));
                set (mo, "fltHold", static_cast<double> (m.fltHold));
                set (mo, "fltDecay", static_cast<double> (m.fltDecay));
                set (mo, "fltSustain", static_cast<double> (m.fltSustain));
                set (mo, "fltRelease", static_cast<double> (m.fltRelease));
                set (mo, "voiceCutoffHz", static_cast<double> (m.voiceCutoffHz));
                set (mo, "voiceResonance", static_cast<double> (m.voiceResonance));
                set (mo, "voiceEnvAmount", static_cast<double> (m.voiceEnvAmount));
                set (mo, "postFilterOn", m.postFilterOn);
                set (mo, "postFilter", model::instruments::postFilterId (m.postFilter));
                set (mo, "postFilterCutoffHz", static_cast<double> (m.postFilterCutoffHz));
                set (mo, "postFilterRes", static_cast<double> (m.postFilterRes));
                set (mo, "postFilterGainDb", static_cast<double> (m.postFilterGainDb));
                set (mo, "echoOn", m.echoOn);
                set (mo, "echoMode", model::instruments::echoModeId (m.echoMode));
                set (mo, "echoTimeMs", static_cast<double> (m.echoTimeMs));
                set (mo, "echoSync", m.echoSync);
                set (mo, "echoDiv", m.echoDiv);
                set (mo, "echoFeedback", static_cast<double> (m.echoFeedback));
                set (mo, "echoMix", static_cast<double> (m.echoMix));
                set (mo, "echoDamping", static_cast<double> (m.echoDamping));
                set (mo, "echoMod", static_cast<double> (m.echoMod));
                set (mo, "spaceOn", m.spaceOn);
                set (mo, "spaceDecay", static_cast<double> (m.spaceDecay));
                set (mo, "spaceSize", static_cast<double> (m.spaceSize));
                set (mo, "spaceMix", static_cast<double> (m.spaceMix));
                set (mo, "spaceDamping", static_cast<double> (m.spaceDamping));
                set (mo, "spaceModDepth", static_cast<double> (m.spaceModDepth));
                set (mo, "spaceModRate", static_cast<double> (m.spaceModRate));
                set (mo, "dynamicsOn", m.dynamicsOn);
                set (mo, "dynamicsMode", model::instruments::dynamicsModeId (m.dynamicsMode));
                set (mo, "dynamicsDrive", static_cast<double> (m.dynamicsDrive));
                set (mo, "dynamicsMix", static_cast<double> (m.dynamicsMix));
                set (mo, "outputTrimDb", static_cast<double> (m.outputTrimDb));
                set (mo, "arpOn", m.arpOn);
                set (mo, "arpDiv", m.arpDiv);
                set (mo, "arpDir", model::instruments::arpDirectionId (m.arpDir));
                set (mo, "arpSwing", static_cast<double> (m.arpSwing));
                set (mo, "arpGate", static_cast<double> (m.arpGate));
                set (mo, "arpOctaves", m.arpOctaves);
                set (mo, "active", m.active);
                set (mo, "seed", static_cast<juce::int64> (m.seed));
                set (o, "mrInstrument", mo);
            }
            if (i.kind == model::InstrumentKind::drummer && i.drummer)
                set (o, "drummer", ms::app::drummerFile::toVar (*i.drummer));
            if (i.kind == model::InstrumentKind::sampler)
            {
                const auto& sm = i.sampler;
                auto so = obj();
                set (so, "file", utf8 (sm.file));
                set (so, "rootKey", sm.rootKey);
                if (sm.pitch != 0.0f)   set (so, "pitch", sm.pitch);
                set (so, "attack", sm.attack);
                set (so, "decay", sm.decay);
                set (so, "sustain", sm.sustain);
                set (so, "release", sm.release);
                set (so, "oneShot", sm.oneShot);
                if (sm.reverse)         set (so, "reverse", true);
                if (sm.cutGroup != 0)   set (so, "cutGroup", sm.cutGroup);
                if (! sm.zones.empty())
                {
                    juce::Array<var> zArr;
                    for (const auto& z : sm.zones)
                    {
                        auto zo = obj();
                        set (zo, "file", utf8 (z.file));
                        set (zo, "rootKey", z.rootKey);
                        set (zo, "lowKey", z.lowKey);
                        set (zo, "highKey", z.highKey);
                        set (zo, "lowVel", z.lowVelocity);
                        set (zo, "highVel", z.highVelocity);
                        if (z.roundRobinGroup > 0) set (zo, "rrGroup", z.roundRobinGroup);
                        if (z.releaseTrigger)      set (zo, "releaseTrigger", true);
                        if (z.gainDb != 0.0f)      set (zo, "gainDb", z.gainDb);
                        if (z.tuneCents != 0.0f)   set (zo, "tuneCents", z.tuneCents);
                        zArr.add (zo);
                    }
                    set (so, "zones", zArr);
                }
                set (o, "sampler", so);
            }
            if (i.solo)
                set (o, "solo", true);
            if (i.swingMix != 1.0f)   // NOLINT: exact default
                set (o, "swingMix", static_cast<double> (i.swingMix));
            if (i.articulationMap)
                set (o, "articulationMap", ms::app::articulationMaps::toVar (*i.articulationMap));
            set (o, "colour", colourText (i.colour));
            set (o, "volume", i.volume);
            set (o, "pan", i.pan);
            set (o, "muted", i.muted);
            set (o, "mixerChannel", i.mixerChannel);
            if (! i.followProgramChanges)
                set (o, "followPrograms", false);
            if (i.midiChannel != 1)
                set (o, "midiChannel", i.midiChannel);
            instruments.add (o);
        }
        set (root, "instruments", instruments);

        juce::Array<var> patterns;
        for (const auto& pat : p.patterns)
        {
            auto o = obj();
            set (o, "id", idText (pat.id));
            set (o, "name", utf8 (pat.name));
            set (o, "colour", colourText (pat.colour));
            set (o, "lengthSteps", pat.lengthSteps);
            if (model::groove::hasOwnMeter (pat))
                set (o, "timeSignature", juce::String (pat.timeSigNumerator) + "/" + juce::String (pat.timeSigDenominator));
            // Membership (ADR-0204): absent = legacy (every instrument shows); an empty array is kept.
            if (pat.members)
            {
                juce::Array<var> ids;
                for (const auto id : *pat.members)
                    ids.add (idText (id));
                set (o, "members", ids);
            }
            if (! pat.role.empty())
                set (o, "role", utf8 (pat.role));

            auto steps = obj();
            for (const auto& [inst, lane] : pat.steps)
            {
                juce::Array<var> values;
                for (auto v : lane)
                    values.add (static_cast<int> (v));
                set (steps, idText (inst).toRawUTF8(), values);
            }
            set (o, "steps", steps);

            auto notes = obj();
            for (const auto& [inst, list] : pat.notes)
            {
                juce::Array<var> values;
                for (const auto& n : list)
                {
                    auto nv = obj();
                    set (nv, "start", n.startBeat);
                    set (nv, "length", n.lengthBeats);
                    set (nv, "key", n.key);
                    set (nv, "velocity", n.velocity);
                    if (n.articulations != 0)  set (nv, "artic", static_cast<int> (n.articulations));
                    if (n.spelling != 0)       set (nv, "spell", static_cast<int> (n.spelling));
                    if (n.muted)               set (nv, "muted", true);
                    // Per-note properties (ADR-0068), only when changed, so older builds still load the song.
                    if (n.pan != 0.5f)         set (nv, "pan", n.pan);
                    if (n.release != 0.5f)     set (nv, "release", n.release);
                    if (n.finePitch != 0.5f)   set (nv, "fine", n.finePitch);
                    if (n.modX != 0.5f)        set (nv, "modX", n.modX);
                    if (n.modY != 0.5f)        set (nv, "modY", n.modY);
                    if (n.group != 0)          set (nv, "group", static_cast<int> (n.group));
                    if (n.slide)               set (nv, "slide", true);
                    if (n.porta)               set (nv, "porta", true);
                    // Tablature (ADR-0205), only when set.
                    if (n.tabString >= 0)      set (nv, "tabStr", static_cast<int> (n.tabString));
                    if (n.tab.any())
                    {
                        auto t = obj();
                        if (n.tab.flags != 0) set (t, "f", static_cast<int> (n.tab.flags));
                        if (n.tab.bend != 0)  set (t, "b", static_cast<int> (n.tab.bend));
                        if (n.tab.slide != 0) set (t, "s", static_cast<int> (n.tab.slide));
                        set (nv, "tab", t);
                    }
                    // Articulations (ADR-0106).
                    if (! n.articulation.empty()) set (nv, "art", utf8 (n.articulation));
                    if (n.articulationAddOns)
                    {
                        juce::Array<var> addOns;
                        for (const auto& a : *n.articulationAddOns)
                            addOns.add (utf8 (a));
                        set (nv, "artAdd", addOns);
                    }
                    values.add (nv);
                }
                set (notes, idText (inst).toRawUTF8(), values);
            }
            set (o, "notes", notes);

            // MIDI controllers: instrument -> lane ("1", "128" = pitch bend) -> [[beat, value], ...]
            auto controls = obj();
            bool anyControls = false;
            for (const auto& [inst, lanes] : pat.controls)
            {
                auto byLane = obj();
                bool any = false;
                for (const auto& [lane, points] : lanes)
                {
                    if (points.empty())
                        continue;
                    juce::Array<var> values;
                    for (const auto& pt : points)
                        values.add (juce::Array<var> { pt.beat, pt.value });
                    set (byLane, juce::String (lane).toRawUTF8(), values);
                    any = true;
                }
                if (any)
                {
                    set (controls, idText (inst).toRawUTF8(), byLane);
                    anyControls = true;
                }
            }
            if (anyControls)
                set (o, "controls", controls);
            patterns.add (o);
        }
        set (root, "patterns", patterns);

        auto trackVar = [] (const model::Track& t)
        {
            auto o = obj();
            set (o, "id", idText (t.id));
            set (o, "name", utf8 (t.name));
            set (o, "kind", model::trackKindName (t.kind));
            if (t.folder != model::invalidId) set (o, "folder", idText (t.folder));
            if (t.group != model::invalidId) set (o, "group", idText (t.group));
            if (t.collapsed) set (o, "collapsed", true);
            set (o, "colour", colourText (t.colour));
            set (o, "muted", t.muted);
            if (t.solo) set (o, "solo", true);
            set (o, "armed", t.armed);
            if (t.recordTrack) set (o, "record", true);
            if (t.monitor != model::InputMonitor::off)
                set (o, "monitor", t.monitor == model::InputMonitor::always ? "always" : "armed");
            if (t.input != model::TrackInput {})
            {
                auto io = obj();
                set (io, "first", t.input.first);
                set (io, "channels", t.input.channels);
                set (o, "input", io);
            }
            set (o, "mixerChannel", t.mixerChannel);
            if (t.height > 0)
                set (o, "height", model::trackRowHeight (t));   // ADR-0087
            if (t.lanesHidden) set (o, "lanesHidden", true);   // ADR-0091
            if (t.contentLock)
            {
                auto lo = obj();   // lock to content (ADR-0072)
                if (t.lockedPattern != model::invalidId) set (lo, "pattern", idText (t.lockedPattern));
                if (! t.lockedAudio.empty()) set (lo, "file", utf8 (t.lockedAudio));
                set (o, "lock", lo);
            }
            if (t.frozen || ! t.frozenStems.empty())
            {
                auto fo = obj();
                set (fo, "on", t.frozen);
                set (fo, "signature", juce::String::toHexString (static_cast<juce::int64> (t.frozenSignature)));
                juce::Array<var> stems;
                for (const auto& stem : t.frozenStems)
                {
                    auto so = obj();
                    set (so, "channel", stem.channel);
                    set (so, "file", utf8 (stem.file));
                    set (so, "start", stem.startBeat);
                    stems.add (so);
                }
                set (fo, "stems", stems);
                set (o, "freeze", fo);
            }

            auto clipVar = [] (const model::Clip& c)
            {
                auto cv = obj();
                set (cv, "kind", c.kind == model::ClipKind::audio ? "audio" : c.kind == model::ClipKind::automation ? "automation" : "pattern");
                set (cv, "start", c.startBeat);
                set (cv, "length", c.lengthBeats);
                if (c.muted) set (cv, "muted", true);
                if (c.kind == model::ClipKind::audio)
                {
                    set (cv, "file", utf8 (c.audioFile));
                    set (cv, "offsetSeconds", c.audioOffsetSeconds);
                    set (cv, "gain", c.gain);
                    if (c.fadeInBeats > 0.0) set (cv, "fadeIn", c.fadeInBeats);
                    if (c.fadeOutBeats > 0.0) set (cv, "fadeOut", c.fadeOutBeats);
                    if (c.fadeInShape != model::FadeShape::linear) set (cv, "fadeInShape", model::fadeShapeName (c.fadeInShape));
                    if (c.fadeOutShape != model::FadeShape::linear) set (cv, "fadeOutShape", model::fadeShapeName (c.fadeOutShape));
                    if (c.loop) set (cv, "loop", true);
                    if (! c.crossfade) set (cv, "crossfade", false);
                    if (! c.processing.empty())
                    {
                        juce::Array<var> steps;   // ADR-0087
                        for (const auto& step : c.processing)
                            steps.add (utf8 (step));
                        set (cv, "processing", steps);
                    }
                    if (! c.effects.empty())
                    {
                        juce::Array<var> clipFx;   // P2-2 per-item FX (ADR-0176)
                        for (const auto& e : c.effects)
                        {
                            auto eo = obj();
                            set (eo, "type", utf8 (e.type));
                            if (e.isPlugin()) set (eo, "plugin", utf8 (e.pluginPath));
                            if (! e.pluginState.empty()) set (eo, "pluginState", utf8 (e.pluginState));
                            if (e.bypassed) set (eo, "bypassed", true);
                            if (e.windowScale > 0.0f && std::isfinite (e.windowScale))
                                set (eo, "windowScale", std::clamp (e.windowScale, 0.5f, 2.0f));
                            if (! e.irPathA.empty()) set (eo, "irPathA", utf8 (e.irPathA));
                            if (! e.irPathB.empty()) set (eo, "irPathB", utf8 (e.irPathB));
                            auto params = obj();
                            for (const auto& [pid, pvalue] : e.params)
                                set (params, pid.c_str(), pvalue);
                            set (eo, "params", params);
                            writeUnknownEffectFields (eo, e.unknownFieldsJson);
                            clipFx.add (eo);
                        }
                        set (cv, "effects", clipFx);
                        if (std::abs (c.fxTailSeconds - 2.0) > 1.0e-4)
                            set (cv, "fxTailSeconds", c.fxTailSeconds);
                    }
                    if (c.sourceBpm > 0.0 && ! c.tempoSourceFile.empty())
                    {
                        set (cv, "sourceBpm", c.sourceBpm);
                        set (cv, "fittedBpm", c.fittedBpm);
                        set (cv, "tempoSource", utf8 (c.tempoSourceFile));
                    }
                    if (c.pitchEdit && ! c.pitchEdit->sourceFile.empty())
                    {
                        const auto& pe = *c.pitchEdit;
                        auto po = obj();
                        set (po, "version", pe.version);
                        set (po, "algorithmVersion", pe.algorithmVersion);
                        set (po, "sourceFile", utf8 (pe.sourceFile));
                        set (po, "sourceSize", static_cast<juce::int64> (pe.sourceSize));
                        set (po, "sourceMtimeMs", static_cast<juce::int64> (pe.sourceMtimeMs));
                        set (po, "sourceSampleRate", pe.sourceSampleRate);
                        set (po, "regionStartSec", pe.regionStartSec);
                        set (po, "regionEndSec", pe.regionEndSec);
                        set (po, "editRevision", idText (pe.editRevision));
                        if (! pe.renderedFile.empty())
                            set (po, "renderedFile", utf8 (pe.renderedFile));
                        if (pe.sibilanceTrimDb != 0.0f) set (po, "sibilanceTrimDb", pe.sibilanceTrimDb);
                        if (pe.breathTrimDb != 0.0f)    set (po, "breathTrimDb", pe.breathTrimDb);
                        juce::Array<var> noteArr;
                        for (const auto& n : pe.notes)
                        {
                            auto no = obj();
                            set (no, "id", idText (n.id));
                            set (no, "startSec", n.startSec);
                            set (no, "endSec", n.endSec);
                            set (no, "origMidiCenter", n.origMidiCenter);
                            if (n.centerOffsetCents != 0.0f) set (no, "centerOffsetCents", n.centerOffsetCents);
                            if (n.driftCorrection != 0.0f)   set (no, "driftCorrection", n.driftCorrection);
                            if (n.vibratoScale != 1.0f)      set (no, "vibratoScale", n.vibratoScale);
                            if (n.locked)                    set (no, "locked", true);
                            if (n.targetStartSec >= 0.0)     set (no, "targetStartSec", n.targetStartSec);
                            if (n.targetEndSec >= 0.0)       set (no, "targetEndSec", n.targetEndSec);
                            if (n.gainDb != 0.0f)            set (no, "gainDb", n.gainDb);
                            if (! n.formantPreserve)         set (no, "formantPreserve", false);
                            if (n.formantShiftSt != 0.0f)    set (no, "formantShiftSt", n.formantShiftSt);
                            if (n.addedVibratoCents != 0.0f) set (no, "addedVibratoCents", n.addedVibratoCents);
                            if (n.addedVibratoHz != 5.5f)    set (no, "addedVibratoHz", n.addedVibratoHz);
                            if (n.rmsDb != -18.0f)           set (no, "rmsDb", n.rmsDb);
                            if (! n.curveAnchors.empty())
                            {
                                juce::Array<var> ca;
                                for (const auto& pt : n.curveAnchors)
                                    ca.add (juce::Array<var> { pt.first, pt.second });
                                set (no, "curveAnchors", ca);
                            }
                            noteArr.add (no);
                        }
                        set (po, "notes", noteArr);
                        if (! pe.protectedSpans.empty())
                        {
                            juce::Array<var> spArr;
                            for (const auto& sp : pe.protectedSpans)
                                spArr.add (juce::Array<var> { sp.first, sp.second });
                            set (po, "protectedSpans", spArr);
                        }
                        set (cv, "pitchEdit", po);
                    }
                }
                else if (c.kind == model::ClipKind::automation)
                {
                    set (cv, "automation", idText (c.automationId));
                    if (c.patternOffsetBeats > 0.0) set (cv, "patternOffset", c.patternOffsetBeats);
                }
                else
                {
                    set (cv, "pattern", idText (c.patternId));
                    if (c.patternOffsetBeats > 0.0) set (cv, "patternOffset", c.patternOffsetBeats);
                }
                if (c.colour != 0) set (cv, "colour", colourText (c.colour));
                if (c.group != model::invalidId) set (cv, "clipGroup", idText (c.group));
                return cv;
            };

            juce::Array<var> clips;
            for (const auto& c : t.clips)
                if (c.takeGroup == model::invalidId)   // comp pieces are rebuilt from the takes on load
                    clips.add (clipVar (c));

            if (! t.takeGroups.empty())
            {
                juce::Array<var> groups;
                for (const auto& g : t.takeGroups)
                {
                    auto gv = obj();
                    set (gv, "from", g.fromBeat);
                    set (gv, "to", g.toBeat);
                    juce::Array<var> takes;
                    for (const auto& take : g.takes)
                    {
                        auto tv = obj();
                        set (tv, "name", utf8 (take.name));
                        juce::Array<var> tclips;
                        for (const auto& c : take.clips)
                            tclips.add (clipVar (c));
                        set (tv, "clips", tclips);
                        takes.add (tv);
                    }
                    set (gv, "takes", takes);
                    juce::Array<var> comp;
                    for (const auto& seg : g.comp)
                    {
                        const auto it = std::find_if (g.takes.begin(), g.takes.end(), [&seg] (const auto& tk) { return tk.id == seg.takeId; });
                        if (it == g.takes.end())
                            continue;
                        juce::Array<var> triple { var (seg.fromBeat), var (seg.toBeat), var (static_cast<int> (it - g.takes.begin())) };
                        comp.add (triple);
                    }
                    set (gv, "comp", comp);
                    if (! g.lockedRanges.empty())
                    {
                        juce::Array<var> locks;
                        for (const auto& l : g.lockedRanges)
                            locks.add (juce::Array<var> { var (l.fromBeat), var (l.toBeat) });
                        set (gv, "lockedRanges", locks);
                    }
                    if (! g.excludedTakes.empty())
                    {
                        juce::Array<var> ex;
                        for (const auto tid : g.excludedTakes)
                        {
                            const auto it = std::find_if (g.takes.begin(), g.takes.end(), [tid] (const auto& tk) { return tk.id == tid; });
                            if (it != g.takes.end())
                                ex.add (static_cast<int> (it - g.takes.begin()));
                        }
                        if (! ex.isEmpty())
                            set (gv, "excludedTakes", ex);
                    }
                    if (! g.alternateComps.empty())
                    {
                        juce::Array<var> alts;
                        for (const auto& alt : g.alternateComps)
                        {
                            auto av = obj();
                            set (av, "name", utf8 (alt.name));
                            juce::Array<var> acomp;
                            for (const auto& seg : alt.comp)
                            {
                                const auto it = std::find_if (g.takes.begin(), g.takes.end(), [&seg] (const auto& tk) { return tk.id == seg.takeId; });
                                if (it == g.takes.end())
                                    continue;
                                acomp.add (juce::Array<var> { var (seg.fromBeat), var (seg.toBeat), var (static_cast<int> (it - g.takes.begin())) });
                            }
                            set (av, "comp", acomp);
                            alts.add (av);
                        }
                        set (gv, "alternateComps", alts);
                    }
                    groups.add (gv);
                }
                set (o, "takeGroups", groups);
            }
            set (o, "clips", clips);
            if (! t.launchSlots.empty())
            {
                juce::Array<var> slots;   // clip launcher (ADR-0086)
                for (const auto& [index, c] : t.launchSlots)
                {
                    auto sv = clipVar (c);
                    set (sv, "slot", index);
                    slots.add (sv);
                }
                set (o, "launchSlots", slots);
            }
            return o;
        };
        auto tracksVar = [&trackVar] (const std::vector<model::Track>& list)
        {
            juce::Array<var> out;
            for (const auto& t : list)
                out.add (trackVar (t));
            return out;
        };
        set (root, "tracks", tracksVar (p.tracks));

        juce::Array<var> mixer;
        for (const auto& m : p.mixer)
        {
            auto channel = channelToVar (m, true);
            // Only the catalog rules ask who named a channel, so earlier songs are saved as before.
            if (p.roleRules == model::RoleRules::catalog && ! m.name.empty() && m.name == m.autoName)
                set (channel, "autoName", true);
            mixer.add (channel);
        }
        set (root, "mixer", mixer);

        // Automation. Effect ids are not stored, so a lane names its effect by its
        // position in the channel's chain.
        juce::Array<var> lanes;
        for (const auto& l : p.automation)
        {
            int effectIndex = -1;
            if (l.target == model::AutomationTarget::effectParam)
            {
                if (l.channel < 0 || l.channel >= static_cast<int> (p.mixer.size()))
                    continue;
                const auto& chain = p.mixer[static_cast<size_t> (l.channel)].effects;
                for (size_t i = 0; i < chain.size(); ++i)
                    if (chain[i].id == l.effectId)
                        effectIndex = static_cast<int> (i);
                if (effectIndex < 0)
                    continue;
            }
            if (l.target == model::AutomationTarget::sendLevel)
            {
                if (l.channel <= 0 || l.channel >= static_cast<int> (p.mixer.size())
                    || l.sendTarget <= 0 || l.sendTarget >= static_cast<int> (p.mixer.size()))
                    continue;
                const auto& sends = p.mixer[static_cast<size_t> (l.channel)].sends;
                if (std::none_of (sends.begin(), sends.end(), [&l] (const model::Send& s) { return s.target == l.sendTarget; }))
                    continue;
            }
            auto o = obj();
            set (o, "target", l.target == model::AutomationTarget::volume ? "volume"
                            : l.target == model::AutomationTarget::pan ? "pan"
                            : l.target == model::AutomationTarget::sendLevel ? "sendLevel" : "effect");
            set (o, "channel", l.channel);
            if (l.target == model::AutomationTarget::sendLevel)
                set (o, "sendTarget", l.sendTarget);
            if (effectIndex >= 0)
            {
                set (o, "effect", effectIndex);
                set (o, "param", utf8 (l.param));
                if (! l.label.empty())
                    set (o, "label", utf8 (l.label));
            }
            if (! l.enabled)
                set (o, "enabled", false);
            if (l.mode != model::AutomationMode::read)
                set (o, "mode", model::automationModeName (l.mode));
            if (l.trim != 0.0f)
                set (o, "trim", l.trim);   // ADR-0091
            if (l.rows > 1)
                set (o, "rows", l.rows);
            if (l.height > 0)
                set (o, "height", l.height);   // ADR-0224
            juce::Array<var> points;
            for (const auto& pt : l.points)
                points.add (std::abs (pt.curve) > 1.0e-4f ? juce::Array<var> { var (pt.beat), var (pt.value), var (pt.curve) }
                                                          : juce::Array<var> { var (pt.beat), var (pt.value) });
            if (! l.followsSong())   // ADR-0222
            {
                set (o, "start", l.startBeat);
                set (o, "length", l.lengthBeats);
            }
            writeShapes (o, l.points);
            set (o, "points", points);
            lanes.add (o);
        }
        if (! lanes.isEmpty())
            set (root, "automation", lanes);

        // Automation clips' curves (ADR-0085), effects named by position as for lanes.
        juce::Array<var> curves;
        for (const auto& a : p.automationClips)
        {
            auto o = obj();
            set (o, "id", idText (a.id));
            set (o, "name", utf8 (a.name));
            if (a.colour != 0) set (o, "colour", colourText (a.colour));
            set (o, "target", a.target == model::AutomationTarget::volume ? "volume"
                            : a.target == model::AutomationTarget::pan ? "pan"
                            : a.target == model::AutomationTarget::sendLevel ? "sendLevel" : "effect");
            int effectIndex = -1;
            if (a.target == model::AutomationTarget::effectParam && a.channel >= 0 && a.channel < static_cast<int> (p.mixer.size()))
            {
                const auto& chain = p.mixer[static_cast<size_t> (a.channel)].effects;
                for (size_t i = 0; i < chain.size(); ++i)
                    if (chain[i].id == a.effectId)
                        effectIndex = static_cast<int> (i);
            }
            bool sendPlayable = true;
            if (a.target == model::AutomationTarget::sendLevel)
            {
                sendPlayable = false;
                if (a.channel > 0 && a.channel < static_cast<int> (p.mixer.size())
                    && a.sendTarget > 0 && a.sendTarget < static_cast<int> (p.mixer.size()))
                {
                    const auto& sends = p.mixer[static_cast<size_t> (a.channel)].sends;
                    sendPlayable = std::any_of (sends.begin(), sends.end(), [&a] (const model::Send& s) { return s.target == a.sendTarget; });
                }
            }
            const bool playable = a.channel >= 0 && a.channel < static_cast<int> (p.mixer.size())
                               && (a.target != model::AutomationTarget::effectParam || effectIndex >= 0)
                               && (a.target != model::AutomationTarget::sendLevel || sendPlayable);
            set (o, "channel", playable ? a.channel : -1);
            if (a.target == model::AutomationTarget::sendLevel && playable)
                set (o, "sendTarget", a.sendTarget);
            if (effectIndex >= 0)
                set (o, "effect", effectIndex);
            if (a.target == model::AutomationTarget::effectParam)
                set (o, "param", utf8 (a.param));
            if (! a.label.empty())
                set (o, "label", utf8 (a.label));
            set (o, "length", a.lengthBeats);
            juce::Array<var> points;
            for (const auto& pt : a.points)
                points.add (std::abs (pt.curve) > 1.0e-4f ? juce::Array<var> { var (pt.beat), var (pt.value), var (pt.curve) }
                                                          : juce::Array<var> { var (pt.beat), var (pt.value) });
            writeShapes (o, a.points);
            set (o, "points", points);
            curves.add (o);
        }
        if (! curves.isEmpty())
            set (root, "automationClips", curves);

        // Looper (optional key): only pads that hold something are written, by index.
        if (! p.looper.isDefault())
        {
            auto lo = obj();
            set (lo, "recordBars", p.looper.recordBars);
            set (lo, "quantize", p.looper.quantize == model::LaunchQuantize::beat ? "beat"
                               : p.looper.quantize == model::LaunchQuantize::off ? "off"
                               : p.looper.quantize == model::LaunchQuantize::loop ? "loop" : "bar");
            if (p.looper.bankSize != 16)         set (lo, "bankSize", p.looper.bankSize);
            if (p.looper.hearInput)              set (lo, "hearInput", true);
            if (! p.looper.capturePerformance)   set (lo, "capturePerformance", false);
            if (p.looper.firstLoopSetsTempo)     set (lo, "firstLoopSetsTempo", true);
            juce::Array<var> pads;
            for (int i = 0; i < model::Looper::numPads; ++i)
            {
                const auto& pad = p.looper.pads[static_cast<size_t> (i)];
                if (pad.empty() && pad.name.empty())
                    continue;
                auto po = obj();
                set (po, "index", i);
                if (! pad.name.empty())       set (po, "name", utf8 (pad.name));
                if (! pad.audioFile.empty())  set (po, "file", utf8 (pad.audioFile));
                set (po, "lengthBeats", pad.lengthBeats);
                set (po, "gain", pad.gain);
                set (po, "channel", pad.mixerChannel);
                if (pad.group > 0)   set (po, "group", pad.group);
                if (pad.oneShot)     set (po, "oneShot", true);
                auto layers = [&] (const std::vector<std::string>& files)
                {
                    juce::Array<var> arr;
                    for (const auto& f : files)
                        arr.add (utf8 (f));
                    return arr;
                };
                if (! pad.undoLayers.empty())  set (po, "undoLayers", layers (pad.undoLayers));
                if (! pad.redoLayers.empty())  set (po, "redoLayers", layers (pad.redoLayers));
                pads.add (po);
            }
            set (lo, "pads", pads);
            set (root, "looper", lo);
        }

        // Markers (optional key)
        auto markersVar = [] (const std::vector<model::Marker>& list)
        {
            juce::Array<var> markers;
            for (const auto& m : list)
            {
                auto mo = obj();
                set (mo, "beat", m.beat);
                set (mo, "name", utf8 (m.name));
                markers.add (mo);
            }
            return markers;
        };
        if (! p.markers.empty())
            set (root, "markers", markersVar (p.markers));

        // Other arrangements (optional keys, ADR-0072): the shown one is the song's own tracks,
        // markers and loop above; the rest are stored here in list order around it.
        if (! p.otherArrangements.empty() || p.arrangementName != "Arrangement")
        {
            set (root, "arrangementName", utf8 (p.arrangementName));
            set (root, "arrangementIndex", p.arrangementIndex);
            juce::Array<var> others;
            for (const auto& a : p.otherArrangements)
            {
                auto ao = obj();
                set (ao, "name", utf8 (a.name));
                set (ao, "loopEnabled", a.loopEnabled);
                set (ao, "loopStart", a.loopStartBeat);
                set (ao, "loopEnd", a.loopEndBeat);
                set (ao, "tracks", tracksVar (a.tracks));
                if (! a.markers.empty())
                    set (ao, "markers", markersVar (a.markers));
                others.add (ao);
            }
            set (root, "otherArrangements", others);
        }

        // Chord lane (optional keys, ADR-0070)
        if (! p.chords.empty())
        {
            juce::Array<var> chords;
            for (const auto& c : p.chords)
                chords.add (chordToVar (c));
            set (root, "chords", chords);
        }
        if (! p.chordParts.empty())
        {
            juce::Array<var> parts;
            for (const auto& part : p.chordParts)
            {
                auto po = obj();
                set (po, "pattern", idText (part.pattern));
                set (po, "instrument", idText (part.instrument));
                set (po, "style", part.style);
                set (po, "signature", juce::String::toHexString (static_cast<juce::int64> (part.signature)));
                parts.add (po);
            }
            set (root, "chordParts", parts);
        }
        if (p.chordLaneShown)
            set (root, "chordLaneShown", true);
        // Key changes and playback transpose (optional keys, ADR-0074)
        if (! p.keyChanges.empty())
        {
            juce::Array<var> keys;
            for (const auto& k : p.keyChanges)
            {
                auto ko = obj();
                set (ko, "beat", k.beat);
                set (ko, "key", utf8 (k.key));
                keys.add (ko);
            }
            set (root, "keyChanges", keys);
        }
        if (p.transpose != 0)
            set (root, "transpose", p.transpose);
        // Lyrics lane (optional keys, ADR-0076)
        if (! p.lyrics.empty())
        {
            juce::Array<var> lines;
            for (const auto& l : p.lyrics)
            {
                auto lo = obj();
                set (lo, "beat", l.beat);
                set (lo, "length", l.lengthBeats);
                set (lo, "text", utf8 (l.text));
                lines.add (lo);
            }
            set (root, "lyrics", lines);
        }
        if (p.lyricsLaneShown)
            set (root, "lyricsLaneShown", true);
        // Lyrics sheet (optional key, ADR-0203): the whole lyric and its lock.
        if (! p.lyricsSheet.empty())
        {
            auto so = obj();
            set (so, "text", utf8 (p.lyricsSheet.text));
            if (p.lyricsSheet.locked)
                set (so, "locked", true);
            set (root, "lyricsSheet", so);
        }
        // Syllable underlays (optional key, ADR-0206), by stable note ids.
        if (! p.lyricAlignments.empty())
        {
            juce::Array<var> list;
            for (const auto& a : p.lyricAlignments)
            {
                auto ao = obj();
                set (ao, "instrument", idText (a.instrument));
                set (ao, "pattern", idText (a.pattern));
                if (a.clip != model::invalidId)
                    set (ao, "clip", idText (a.clip));
                set (ao, "sheetHash", juce::String::toHexString (static_cast<juce::int64> (a.sheetHash)));
                juce::Array<var> syl;
                // Note ids are issued afresh on load, so a syllable names its note by position in the
                // instrument's list, with start and key to verify it on load.
                const auto* pat = p.findPattern (a.pattern);
                const std::vector<model::Note>* noteList = nullptr;
                if (pat != nullptr)
                    if (const auto it = pat->notes.find (a.instrument); it != pat->notes.end())
                        noteList = &it->second;
                for (const auto& s : a.syllables)
                {
                    auto so = obj();
                    int index = -1;
                    if (noteList != nullptr)
                        for (size_t i = 0; i < noteList->size(); ++i)
                            if ((*noteList)[i].id == s.note)
                            {
                                index = static_cast<int> (i);
                                set (so, "start", (*noteList)[i].startBeat);
                                set (so, "key", (*noteList)[i].key);
                                break;
                            }
                    set (so, "i", index);
                    set (so, "t", utf8 (s.text));
                    if (s.hyphen) set (so, "h", true);
                    if (s.extend) set (so, "x", true);
                    syl.add (so);
                }
                set (ao, "syllables", syl);
                list.add (ao);
            }
            set (root, "lyricAlignments", list);
        }
        if (! p.guideTicks.empty())
        {
            auto guides = obj();
            for (const auto& [guide, steps] : p.guideTicks)
            {
                juce::Array<var> ids;
                for (const auto& step : steps)
                    ids.add (var (utf8 (step)));
                if (! ids.isEmpty() && ! guide.empty())
                    guides.getDynamicObject()->setProperty (juce::Identifier (utf8 (guide)), ids);
            }
            set (root, "guideTicks", guides);
        }
        if (! p.articulationFallbacks.empty())
        {
            auto fallbacks = obj();
            for (const auto& [from, to] : p.articulationFallbacks)
                set (fallbacks, from.c_str(), utf8 (to));
            set (root, "articulationFallbacks", fallbacks);
        }
        if (! p.trackGroups.empty())
        {
            juce::Array<var> list;
            for (const auto& g : p.trackGroups)
            {
                auto o = obj();
                set (o, "id", idText (g.id));
                set (o, "name", utf8 (g.name));
                if (g.bus > 0) set (o, "bus", g.bus);
                if (g.folder != model::invalidId) set (o, "folder", idText (g.folder));
                set (o, "linkControls", g.linkControls);
                set (o, "linkEdits", g.linkEdits);
                list.add (o);
            }
            set (root, "trackGroups", list);
        }
        if (! p.vcas.empty())
        {
            juce::Array<var> list;
            for (const auto& v : p.vcas)
            {
                auto o = obj();
                set (o, "id", idText (v.id));
                set (o, "name", utf8 (v.name));
                if (v.gain != 1.0f) set (o, "gain", static_cast<double> (v.gain));
                if (v.muted)        set (o, "muted", true);
                juce::Array<var> chs;
                for (const auto c : v.channels)
                    chs.add (c);
                set (o, "channels", chs);
                list.add (o);
            }
            set (root, "vcas", list);
        }
        if (! p.mixSnapshots.empty())
        {
            juce::Array<var> list;
            for (const auto& snap : p.mixSnapshots)
            {
                auto o = obj();
                set (o, "id", idText (snap.id));
                set (o, "name", utf8 (snap.name));
                juce::Array<var> chs;
                for (const auto& sc : snap.channels)
                {
                    auto co = obj();
                    set (co, "channel", sc.channel);
                    set (co, "volume", static_cast<double> (sc.volume));
                    if (sc.pan != 0.0f)            set (co, "pan", static_cast<double> (sc.pan));
                    if (sc.muted)                  set (co, "muted", true);
                    if (sc.solo)                   set (co, "solo", true);
                    if (sc.mono)                   set (co, "mono", true);
                    if (! sc.effectsOn)            set (co, "effectsOn", false);
                    if (! sc.eq.isDefault())
                    {
                        auto eqo = obj();
                        set (eqo, "lowFreq", static_cast<double> (sc.eq.lowFreq));
                        set (eqo, "lowGain", static_cast<double> (sc.eq.lowGain));
                        set (eqo, "midFreq", static_cast<double> (sc.eq.midFreq));
                        set (eqo, "midGain", static_cast<double> (sc.eq.midGain));
                        set (eqo, "midWidth", static_cast<double> (sc.eq.midWidth));
                        set (eqo, "highFreq", static_cast<double> (sc.eq.highFreq));
                        set (eqo, "highGain", static_cast<double> (sc.eq.highGain));
                        set (co, "eq", eqo);
                    }
                    if (sc.invertPolarity)         set (co, "invertPolarity", true);
                    if (sc.separation != 0.0f)     set (co, "separation", static_cast<double> (sc.separation));
                    if (sc.swapSides)              set (co, "swapSides", true);
                    if (sc.delayMs != 0.0f)        set (co, "delayMs", static_cast<double> (sc.delayMs));
                    if (! sc.sends.empty())
                    {
                        juce::Array<var> sends;
                        for (const auto& ss : sc.sends)
                        {
                            auto so = obj();
                            set (so, "target", ss.target);
                            set (so, "level", static_cast<double> (ss.level));
                            if (ss.preFader) set (so, "preFader", true);
                            if (ss.muted)    set (so, "muted", true);
                            if (ss.inverted) set (so, "inverted", true);
                            sends.add (so);
                        }
                        set (co, "sends", sends);
                    }
                    if (! sc.effectBypassed.empty())
                    {
                        juce::Array<var> bypasses;
                        for (const bool b : sc.effectBypassed)
                            bypasses.add (b);
                        set (co, "effectBypassed", bypasses);
                    }
                    chs.add (co);
                }
                set (o, "channels", chs);
                list.add (o);
            }
            set (root, "mixSnapshots", list);
        }
        if (p.launchSync != model::LaunchQuantize::bar)
            set (root, "launchSync", p.launchSync == model::LaunchQuantize::beat ? "beat" : "off");
        if (! p.keepPerformance)
            set (root, "keepPerformance", false);

        // Video (optional key, ADR-0051)
        if (p.video)
        {
            const auto& v = *p.video;
            auto vo = obj();
            set (vo, "file", utf8 (v.file));
            set (vo, "start", v.startSeconds);
            if (! v.laneShown)   set (vo, "laneShown", false);
            if (! v.playerShown) set (vo, "playerShown", false);
            set (vo, "duration", v.durationSeconds);
            set (vo, "width", v.width);
            set (vo, "height", v.height);
            set (vo, "fps", v.fps);
            set (root, "video", vo);
        }

        if (! p.tempoPoints.empty())
        {
            juce::Array<var> points;
            for (const auto& pt : p.tempoPoints)
            {
                auto po = obj();
                set (po, "beat", pt.beat);
                set (po, "bpm", pt.bpm);
                points.add (po);
            }
            set (root, "tempoPoints", points);
        }

        // Routing workspace view state (v5.1, optional key: omitted when default).
        if (! p.routingView.isDefault())
        {
            const auto& rv = p.routingView;
            auto rvo = obj();
            set (rvo, "version", rv.version);
            if (rv.matrixMode) set (rvo, "matrixMode", true);
            if (rv.labelMode != model::RoutingLabelMode::autoSmart)
                set (rvo, "labelMode", model::routingLabelModeName (rv.labelMode));
            if (rv.groupByRole) set (rvo, "groupByRole", true);
            if (rv.maximizedRequested) set (rvo, "maximizedRequested", true);
            if (rv.hasSavedCamera && std::isfinite (rv.zoom) && std::isfinite (rv.centerX) && std::isfinite (rv.centerY))
            {
                set (rvo, "hasSavedCamera", true);
                set (rvo, "zoom", static_cast<double> (rv.zoom));
                set (rvo, "centerX", static_cast<double> (rv.centerX));
                set (rvo, "centerY", static_cast<double> (rv.centerY));
            }
            if (rv.matrixScrollX != 0) set (rvo, "matrixScrollX", rv.matrixScrollX);
            if (rv.matrixScrollY != 0) set (rvo, "matrixScrollY", rv.matrixScrollY);
            if (rv.rackPlaced && std::isfinite (rv.rackX) && std::isfinite (rv.rackY))
            {
                set (rvo, "rackPlaced", true);
                set (rvo, "rackX", static_cast<double> (rv.rackX));
                set (rvo, "rackY", static_cast<double> (rv.rackY));
            }
            if (rv.rackLocked) set (rvo, "rackLocked", true);
            if (! rv.destinations.empty())
            {
                juce::Array<var> dests;
                for (const auto& d : rv.destinations)
                {
                    auto dobj = obj();
                    set (dobj, "id", utf8 (d.id));
                    set (dobj, "pairIndex", d.pairIndex);
                    if (d.placed && std::isfinite (d.x) && std::isfinite (d.y))
                    {
                        set (dobj, "placed", true);
                        set (dobj, "x", static_cast<double> (d.x));
                        set (dobj, "y", static_cast<double> (d.y));
                    }
                    if (! d.attached) set (dobj, "attached", false);
                    if (d.locked) set (dobj, "locked", true);
                    dests.add (dobj);
                }
                set (rvo, "destinations", dests);
            }
            if (! rv.groups.empty())
            {
                juce::Array<var> grps;
                for (const auto& g : rv.groups)
                {
                    auto gobj = obj();
                    set (gobj, "id", utf8 (g.id));
                    set (gobj, "name", utf8 (g.name));
                    if (g.isAutoFamily)
                    {
                        set (gobj, "isAutoFamily", true);
                        set (gobj, "family", model::roleFamilyId (g.family));
                    }
                    juce::Array<var> mems;
                    for (const auto mk : g.memberKeys)
                        mems.add (idText (mk));
                    set (gobj, "members", mems);
                    if (g.collapsed) set (gobj, "collapsed", true);
                    if (g.locked) set (gobj, "locked", true);
                    if (std::isfinite (g.x) && std::isfinite (g.y) && (g.x != 0.0f || g.y != 0.0f))
                    {
                        set (gobj, "x", static_cast<double> (g.x));
                        set (gobj, "y", static_cast<double> (g.y));
                    }
                    grps.add (gobj);
                }
                set (rvo, "groups", grps);
            }
            set (root, "routingView", rvo);
        }

        for (const auto* key : extraKeys)
            if (extras.hasProperty (key) && ! root.hasProperty (key))
                set (root, key, extras[key]);

        return juce::JSON::toString (root, false, 6);
    }

    core::Result projectFromJson (const juce::String& json, model::Project& out, juce::var* extras)
    {
        var root;
        if (const auto parsed = juce::JSON::parse (json, root); parsed.failed())
            return core::Result::failure ("This file is not valid JSON: " + parsed.getErrorMessage().toStdString());

        if (root["format"].toString() != "music-studio-song")
            return core::Result::failure ("This is not a Music Studio song file.");

        const int version = root["version"];
        if (version > songFormatVersion)
            return core::Result::failure ("This song was saved by a newer version of Music Studio.");

        model::Project p;
        p.mixer.clear();
        p.bpm = juce::jlimit (20.0, 999.0, num (root["bpm"], 120.0));
        const auto sig = root["timeSignature"].toString();
        if (sig.contains ("/"))
        {
            p.timeSigNumerator = juce::jlimit (1, 32, sig.upToFirstOccurrenceOf ("/", false, false).getIntValue());
            p.timeSigDenominator = juce::jlimit (1, 32, sig.fromFirstOccurrenceOf ("/", false, false).getIntValue());
        }
        p.swing = juce::jlimit (0.0, 1.0, num (root["swing"], 0.0));
        p.panLaw = model::panLawFromName (str (root["panLaw"]));
        // Missing, damaged or from before the choice: the original rules (ADR-0215).
        if (const auto& rules = root["roleRules"]; isNumber (rules) && static_cast<double> (rules) >= 2.0)
            p.roleRules = model::RoleRules::catalog;
        p.loopEnabled = flag (root["loopEnabled"], true);
        p.loopStartBeat = num (root["loopStart"], 0.0);
        p.loopEndBeat = num (root["loopEnd"], 16.0);

        if (const auto& io = root["songInfo"]; io.isObject())
        {
            for (const auto& spec : model::songFields())
                if (const auto& v = io[spec.jsonKey]; v.isString())
                    p.info[spec.field] = str (v);
            p.info = model::sanitised (std::move (p.info));   // a hand-edited file cannot carry a bad key or date
        }

        model::Id maxId = 0;
        auto track = [&maxId] (model::Id id) { maxId = std::max (maxId, id); return id; };

        if (const auto* arr = root["instruments"].getArray())
            for (const auto& v : *arr)
            {
                model::Instrument i;
                i.id = track (idFrom (v["id"]));
                i.name = str (v["name"]);
                const auto rawKindStr = str (v["kind"]);
                const auto parsedKind = model::instrumentKindFromString (rawKindStr);
                if (parsedKind.has_value())
                    i.kind = *parsedKind;
                else if (v["mrInstrument"].isObject())
                    i.kind = model::InstrumentKind::mrInstrument;   // never silently fall back to synth when mrInstrument block is present
                else
                    i.kind = model::InstrumentKind::synth;
                if (const auto& mo = v["mrInstrument"]; mo.isObject() && i.kind == model::InstrumentKind::mrInstrument)
                {
                    const auto familyId = str (mo["familyId"]);
                    auto m = model::instruments::defaultStateForFamily (familyId);
                    m.schemaVersion = static_cast<int> (num (mo["schemaVersion"], model::instruments::currentSchemaVersion));
                    if (! familyId.empty())
                        m.familyId = familyId;
                    if (mo.hasProperty ("patchId"))         m.patchId = str (mo["patchId"]);
                    if (mo.hasProperty ("contentRevision")) m.contentRevision = str (mo["contentRevision"]);
                    if (mo.hasProperty ("contentHash"))     m.contentHash = str (mo["contentHash"]);
                    if (mo.hasProperty ("quality"))         m.quality = model::instruments::qualityFromId (str (mo["quality"]));
                    auto loadArr = [&] (const char* key, std::array<float, model::instruments::macroCount>& dst)
                    {
                        if (const auto* arr = mo[key].getArray())
                            for (int k = 0; k < std::min (arr->size(), model::instruments::macroCount); ++k)
                                dst[static_cast<size_t> (k)] = static_cast<float> (num ((*arr)[k], dst[static_cast<size_t> (k)]));
                    };
                    loadArr ("macros", m.macros);
                    loadArr ("bankA", m.bankA);
                    loadArr ("bankB", m.bankB);
                    m.bankBActive        = flag (mo["bankBActive"], false);
                    m.lockPitch          = flag (mo["lockPitch"], false);
                    m.lockFilter         = flag (mo["lockFilter"], false);
                    m.lockEnvelopes      = flag (mo["lockEnvelopes"], false);
                    m.lockFx             = flag (mo["lockFx"], false);
                    m.transposeSemitones = static_cast<int> (num (mo["transposeSemitones"], m.transposeSemitones));
                    m.tuneCents          = static_cast<float> (num (mo["tuneCents"], m.tuneCents));
                    m.ampAttack          = static_cast<float> (num (mo["ampAttack"], m.ampAttack));
                    m.ampHold            = static_cast<float> (num (mo["ampHold"], m.ampHold));
                    m.ampDecay           = static_cast<float> (num (mo["ampDecay"], m.ampDecay));
                    m.ampSustain         = static_cast<float> (num (mo["ampSustain"], m.ampSustain));
                    m.ampRelease         = static_cast<float> (num (mo["ampRelease"], m.ampRelease));
                    m.fltAttack          = static_cast<float> (num (mo["fltAttack"], m.fltAttack));
                    m.fltHold            = static_cast<float> (num (mo["fltHold"], m.fltHold));
                    m.fltDecay           = static_cast<float> (num (mo["fltDecay"], m.fltDecay));
                    m.fltSustain         = static_cast<float> (num (mo["fltSustain"], m.fltSustain));
                    m.fltRelease         = static_cast<float> (num (mo["fltRelease"], m.fltRelease));
                    m.voiceCutoffHz      = static_cast<float> (num (mo["voiceCutoffHz"], m.voiceCutoffHz));
                    m.voiceResonance     = static_cast<float> (num (mo["voiceResonance"], m.voiceResonance));
                    m.voiceEnvAmount     = static_cast<float> (num (mo["voiceEnvAmount"], m.voiceEnvAmount));
                    m.postFilterOn       = flag (mo["postFilterOn"], m.postFilterOn);
                    if (mo.hasProperty ("postFilter"))
                        m.postFilter = model::instruments::postFilterFromId (str (mo["postFilter"])).value_or (model::instruments::PostFilterMode::lp12a);
                    m.postFilterCutoffHz = static_cast<float> (num (mo["postFilterCutoffHz"], m.postFilterCutoffHz));
                    m.postFilterRes      = static_cast<float> (num (mo["postFilterRes"], m.postFilterRes));
                    m.postFilterGainDb   = static_cast<float> (num (mo["postFilterGainDb"], m.postFilterGainDb));
                    m.echoOn             = flag (mo["echoOn"], m.echoOn);
                    if (mo.hasProperty ("echoMode")) m.echoMode = model::instruments::echoModeFromId (str (mo["echoMode"]));
                    m.echoTimeMs         = static_cast<float> (num (mo["echoTimeMs"], m.echoTimeMs));
                    m.echoSync           = flag (mo["echoSync"], m.echoSync);
                    m.echoDiv            = static_cast<int> (num (mo["echoDiv"], m.echoDiv));
                    m.echoFeedback       = static_cast<float> (num (mo["echoFeedback"], m.echoFeedback));
                    m.echoMix            = static_cast<float> (num (mo["echoMix"], m.echoMix));
                    m.echoDamping        = static_cast<float> (num (mo["echoDamping"], m.echoDamping));
                    m.echoMod            = static_cast<float> (num (mo["echoMod"], m.echoMod));
                    m.spaceOn            = flag (mo["spaceOn"], m.spaceOn);
                    m.spaceDecay         = static_cast<float> (num (mo["spaceDecay"], m.spaceDecay));
                    m.spaceSize          = static_cast<float> (num (mo["spaceSize"], m.spaceSize));
                    m.spaceMix           = static_cast<float> (num (mo["spaceMix"], m.spaceMix));
                    m.spaceDamping       = static_cast<float> (num (mo["spaceDamping"], m.spaceDamping));
                    m.spaceModDepth      = static_cast<float> (num (mo["spaceModDepth"], m.spaceModDepth));
                    m.spaceModRate       = static_cast<float> (num (mo["spaceModRate"], m.spaceModRate));
                    m.dynamicsOn         = flag (mo["dynamicsOn"], m.dynamicsOn);
                    if (mo.hasProperty ("dynamicsMode")) m.dynamicsMode = model::instruments::dynamicsModeFromId (str (mo["dynamicsMode"]));
                    m.dynamicsDrive      = static_cast<float> (num (mo["dynamicsDrive"], m.dynamicsDrive));
                    m.dynamicsMix        = static_cast<float> (num (mo["dynamicsMix"], m.dynamicsMix));
                    m.outputTrimDb       = static_cast<float> (num (mo["outputTrimDb"], m.outputTrimDb));
                    m.arpOn              = flag (mo["arpOn"], m.arpOn);
                    m.arpDiv             = static_cast<int> (num (mo["arpDiv"], m.arpDiv));
                    if (mo.hasProperty ("arpDir")) m.arpDir = model::instruments::arpDirectionFromId (str (mo["arpDir"]));
                    m.arpSwing           = static_cast<float> (num (mo["arpSwing"], m.arpSwing));
                    m.arpGate            = static_cast<float> (num (mo["arpGate"], m.arpGate));
                    m.arpOctaves         = static_cast<int> (num (mo["arpOctaves"], m.arpOctaves));
                    m.active             = flag (mo["active"], true);
                    if (mo.hasProperty ("seed"))
                        m.seed = static_cast<std::uint32_t> (static_cast<juce::int64> (mo["seed"]));
                    m.missingDefinition = (model::instruments::findLeadByFamily (m.familyId) == nullptr);
                    // Preserve any unknown future fields intact across load/save cycles (I18).
                    if (auto* dyn = mo.getDynamicObject())
                    {
                        static const std::set<std::string> known {
                            "schemaVersion","familyId","patchId","contentRevision","contentHash","quality",
                            "macros","bankA","bankB","bankBActive","lockPitch","lockFilter","lockEnvelopes","lockFx",
                            "transposeSemitones","tuneCents","ampAttack","ampHold","ampDecay","ampSustain","ampRelease",
                            "fltAttack","fltHold","fltDecay","fltSustain","fltRelease","voiceCutoffHz","voiceResonance",
                            "voiceEnvAmount","postFilterOn","postFilter","postFilterCutoffHz","postFilterRes","postFilterGainDb",
                            "echoOn","echoMode","echoTimeMs","echoSync","echoDiv","echoFeedback","echoMix","echoDamping","echoMod",
                            "spaceOn","spaceDecay","spaceSize","spaceMix","spaceDamping","spaceModDepth","spaceModRate",
                            "dynamicsOn","dynamicsMode","dynamicsDrive","dynamicsMix","outputTrimDb",
                            "arpOn","arpDiv","arpDir","arpSwing","arpGate","arpOctaves","active","seed"
                        };
                        auto unk = obj();
                        bool anyUnk = false;
                        for (const auto& prop : dyn->getProperties())
                            if (known.count (prop.name.toString().toStdString()) == 0)
                            {
                                unk.getDynamicObject()->setProperty (prop.name, prop.value);
                                anyUnk = true;
                            }
                        if (anyUnk)
                            m.unknownFieldsJson = juce::JSON::toString (unk, true).toStdString();
                    }
                    model::instruments::clampState (m);
                    i.mrInstrument = std::move (m);
                }
                if (i.kind == model::InstrumentKind::drummer)
                    i.drummer = v["drummer"].isObject() ? ms::app::drummerFile::fromVar (v["drummer"]) : model::drummer::makeKit ("studio");
                i.pluginPath = str (v["plugin"]);
                if (i.kind == model::InstrumentKind::plugin)
                    i.pluginState = pluginState (v["pluginState"]);
                i.preset = v["preset"].isVoid() ? "keys" : str (v["preset"]);
                i.tabTuning = str (v["tabTuning"]);
                i.tabCapo = juce::jlimit (0, 12, static_cast<int> (num (v["tabCapo"], 0)));
                if (const auto& so = v["synth"]; so.isObject() && i.kind == model::InstrumentKind::synth)
                {
                    auto patch = model::synth::presetPatch (i.preset);
                    for (const auto& param : model::synth::params())
                        if (const auto& value = so[param.id]; ! value.isVoid())
                            model::synth::set (patch, param, static_cast<float> (num (value, model::synth::get (patch, param))));
                    i.synth = patch;
                }
                i.bank = std::clamp (static_cast<int> (num (v["bank"], 0)), 0, 128);
                i.program = std::clamp (static_cast<int> (num (v["program"], 0)), 0, 127);
                i.soundFont = str (v["soundFont"]);
                i.colour = colourFrom (v["colour"], i.colour);
                i.volume = static_cast<float> (num (v["volume"], 0.8));
                i.pan = static_cast<float> (num (v["pan"], 0.0));
                i.muted = flag (v["muted"], false);
                i.mixerChannel = static_cast<int> (num (v["mixerChannel"], 0));
                i.followProgramChanges = flag (v["followPrograms"], true);
                i.midiChannel = std::clamp (static_cast<int> (num (v["midiChannel"], 1)), 1, 16);
                i.solo = flag (v["solo"], false);
                i.swingMix = static_cast<float> (juce::jlimit (0.0, 1.0, num (v["swingMix"], 1.0)));
                if (const auto& am = v["articulationMap"]; am.isObject())
                {
                    juce::StringArray ignored;   // a song only holds maps this app wrote
                    i.articulationMap = ms::app::articulationMaps::fromVar (am, ignored);
                }
                if (const auto& po = v["plucked"]; po.isObject())
                {
                    auto& pl = i.plucked;
                    pl.excitationPosition = static_cast<float> (std::clamp (num (po["excitationPosition"], 0.22), 0.05, 0.50));
                    pl.damping            = static_cast<float> (std::clamp (num (po["damping"], 0.28), 0.0, 1.0));
                    pl.velocityResponse   = static_cast<float> (std::clamp (num (po["velocityResponse"], 0.72), 0.0, 1.0));
                    pl.tuningCents        = static_cast<float> (std::clamp (num (po["tuningCents"], 0.0), -100.0, 100.0));
                    pl.release            = static_cast<float> (std::clamp (num (po["release"], 0.16), 0.015, 2.0));
                    pl.bodyResonance      = static_cast<float> (std::clamp (num (po["bodyResonance"], 0.38), 0.0, 1.0));
                }
                if (const auto& so = v["sampler"]; so.isObject())
                {
                    auto& sm = i.sampler;
                    sm.file = str (so["file"]);
                    sm.rootKey = std::clamp (static_cast<int> (num (so["rootKey"], 60)), 0, 127);
                    sm.pitch = static_cast<float> (std::clamp (num (so["pitch"], 0.0), -48.0, 48.0));
                    sm.attack = static_cast<float> (std::clamp (num (so["attack"], 0.0), 0.0, 10.0));
                    sm.decay = static_cast<float> (std::clamp (num (so["decay"], 0.0), 0.0, 10.0));
                    sm.sustain = static_cast<float> (std::clamp (num (so["sustain"], 1.0), 0.0, 1.0));
                    sm.release = static_cast<float> (std::clamp (num (so["release"], 0.02), 0.0, 10.0));
                    sm.oneShot = flag (so["oneShot"], true);
                    sm.reverse = flag (so["reverse"], false);
                    sm.cutGroup = std::clamp (static_cast<int> (num (so["cutGroup"], 0)), 0, model::SamplerSettings::maxCutGroup);
                    if (const auto* zArr = so["zones"].getArray())
                        for (const auto& zv : *zArr)
                        {
                            model::SamplerZone z;
                            z.file = str (zv["file"]);
                            if (z.file.empty())
                                continue;
                            z.rootKey = std::clamp (static_cast<int> (num (zv["rootKey"], 60)), 0, 127);
                            z.lowKey = std::clamp (static_cast<int> (num (zv["lowKey"], 0)), 0, 127);
                            z.highKey = std::clamp (static_cast<int> (num (zv["highKey"], 127)), z.lowKey, 127);
                            z.lowVelocity = std::clamp (static_cast<int> (num (zv["lowVel"], 1)), 1, 127);
                            z.highVelocity = std::clamp (static_cast<int> (num (zv["highVel"], 127)), z.lowVelocity, 127);
                            z.roundRobinGroup = std::clamp (static_cast<int> (num (zv["rrGroup"], 0)), 0, 64);
                            z.releaseTrigger = flag (zv["releaseTrigger"], false);
                            z.gainDb = static_cast<float> (std::clamp (num (zv["gainDb"], 0.0), -24.0, 12.0));
                            z.tuneCents = static_cast<float> (std::clamp (num (zv["tuneCents"], 0.0), -100.0, 100.0));
                            sm.zones.push_back (std::move (z));
                        }
                }
                p.instruments.push_back (i);
            }

        if (const auto* arr = root["patterns"].getArray())
            for (const auto& v : *arr)
            {
                model::Pattern pat;
                pat.id = track (idFrom (v["id"]));
                pat.name = str (v["name"]);
                pat.colour = colourFrom (v["colour"], pat.colour);
                pat.lengthSteps = juce::jlimit (1, model::maxPatternSteps, static_cast<int> (num (v["lengthSteps"], 16)));
                if (const auto own = v["timeSignature"].toString(); own.contains ("/"))
                {
                    const model::groove::Meter m { own.upToFirstOccurrenceOf ("/", false, false).getIntValue(),
                                                   own.fromFirstOccurrenceOf ("/", false, false).getIntValue() };
                    if (model::groove::isValid (m))
                    {
                        pat.timeSigNumerator = m.numerator;
                        pat.timeSigDenominator = m.denominator;
                    }
                }

                if (const auto* ids = v["members"].getArray())
                {
                    std::vector<model::Id> members;
                    for (const auto& idv : *ids)
                        if (const auto id = idFrom (idv); id != model::invalidId
                            && std::find (members.begin(), members.end(), id) == members.end())
                            members.push_back (id);
                    pat.members = std::move (members);   // stale ids are dropped once instruments are known
                }
                if (const auto role = model::patterns::familyFromId (str (v["role"]).c_str()); role != model::patterns::RoleFamily::none)
                    pat.role = model::patterns::familyId (role);

                if (auto* steps = v["steps"].getDynamicObject())
                    for (const auto& prop : steps->getProperties())
                    {
                        auto& lane = pat.steps[static_cast<model::Id> (prop.name.toString().getLargeIntValue())];
                        if (const auto* values = prop.value.getArray())
                            for (const auto& s : *values)
                                lane.push_back (static_cast<std::uint8_t> (juce::jlimit (0, 127, static_cast<int> (s))));
                    }

                if (auto* notes = v["notes"].getDynamicObject())
                    for (const auto& prop : notes->getProperties())
                    {
                        auto& list = pat.notes[static_cast<model::Id> (prop.name.toString().getLargeIntValue())];
                        if (const auto* values = prop.value.getArray())
                            for (const auto& nv : *values)
                            {
                                model::Note n;
                                n.startBeat = num (nv["start"], 0.0);
                                n.lengthBeats = num (nv["length"], 0.25);
                                n.key = juce::jlimit (0, 127, static_cast<int> (num (nv["key"], 60)));
                                n.velocity = static_cast<float> (juce::jlimit (0.0, 1.0, num (nv["velocity"], 0.8)));
                                n.articulations = static_cast<std::uint8_t> (juce::jlimit (0, 63, static_cast<int> (num (nv["artic"], 0))));
                                n.spelling = static_cast<std::int8_t> (juce::jlimit (-1, 1, static_cast<int> (num (nv["spell"], 0))));
                                n.muted = flag (nv["muted"], false);
                                auto unit = [&nv] (const char* name) { return static_cast<float> (juce::jlimit (0.0, 1.0, num (nv[name], 0.5))); };
                                n.pan = unit ("pan");
                                n.release = unit ("release");
                                n.finePitch = unit ("fine");
                                n.modX = unit ("modX");
                                n.modY = unit ("modY");
                                n.group = static_cast<std::uint8_t> (juce::jlimit (0, model::noteGroups - 1, static_cast<int> (num (nv["group"], 0))));
                                n.slide = flag (nv["slide"], false);
                                n.porta = flag (nv["porta"], false);
                                if (! nv["tabStr"].isVoid())
                                    n.tabString = static_cast<std::int8_t> (juce::jlimit (-1, 11, static_cast<int> (num (nv["tabStr"], -1))));
                                if (const auto& t = nv["tab"]; t.isObject())
                                {
                                    n.tab.flags = static_cast<std::uint8_t> (static_cast<int> (num (t["f"], 0)) & 0x7f);
                                    n.tab.bend = static_cast<std::int8_t> (juce::jlimit (0, 2, static_cast<int> (num (t["b"], 0))));
                                    n.tab.slide = static_cast<std::int8_t> (juce::jlimit (-1, 1, static_cast<int> (num (t["s"], 0))));
                                }
                                n.articulation = str (nv["art"]);
                                if (const auto* addOns = nv["artAdd"].getArray())
                                {
                                    n.articulationAddOns.emplace();
                                    for (const auto& a : *addOns)
                                        if (a.isString() && n.articulationAddOns->size() < 16)
                                            n.articulationAddOns->push_back (a.toString().toStdString());
                                }
                                list.push_back (n);
                            }
                    }
                if (auto* controls = v["controls"].getDynamicObject())
                    for (const auto& prop : controls->getProperties())
                        if (auto* lanes = prop.value.getDynamicObject())
                            for (const auto& lane : lanes->getProperties())
                            {
                                const auto number = lane.name.toString().getIntValue();
                                const auto* values = lane.value.getArray();
                                if (number < 0 || number > model::lastControlLane || values == nullptr)
                                    continue;
                                std::vector<model::ControlPoint> points;
                                for (const auto& pv : *values)
                                    if (const auto* pair = pv.getArray(); pair != nullptr && pair->size() >= 2)
                                        points.push_back ({ std::max (0.0, num ((*pair)[0], 0.0)),
                                                            static_cast<float> (juce::jlimit (0.0, 1.0, num ((*pair)[1], 0.0))) });
                                auto& target = pat.controls[static_cast<model::Id> (prop.name.toString().getLargeIntValue())][number];
                                model::replaceControlRange (target, 0.0, 0.0, points);   // sorts and caps
                            }
                p.patterns.push_back (std::move (pat));
            }

        auto trackFrom = [&] (const var& v)
            {
                model::Track t;
                t.id = track (idFrom (v["id"]));
                t.name = str (v["name"]);
                t.kind = model::trackKindFromName (str (v["kind"]), model::TrackKind::audio);
                t.folder = v.hasProperty ("folder") ? idFrom (v["folder"]) : model::invalidId;
                t.group = v.hasProperty ("group") ? idFrom (v["group"]) : model::invalidId;
                t.collapsed = flag (v["collapsed"], false);
                t.colour = colourFrom (v["colour"], t.colour);
                t.muted = flag (v["muted"], false);
                t.solo = flag (v["solo"], false);
                t.armed = flag (v["armed"], false);
                t.recordTrack = t.kind == model::TrackKind::audio && flag (v["record"], false);
                {
                    const auto monitor = v["monitor"].toString();
                    t.monitor = monitor == "always" ? model::InputMonitor::always
                              : monitor == "armed"  ? model::InputMonitor::armed : model::InputMonitor::off;
                }
                if (const auto& iv = v["input"]; iv.isObject())
                {
                    t.input.channels = std::clamp (static_cast<int> (num (iv["channels"], 2.0)), 0, 2);
                    t.input.first = std::clamp (static_cast<int> (num (iv["first"], 0.0)), 0, model::TrackInput::maxInputs - t.input.channels);
                    if (t.input.none()) t.input.first = 0;
                }
                t.mixerChannel = static_cast<int> (num (v["mixerChannel"], 0));
                t.lanesHidden = flag (v["lanesHidden"], false);
                if (v.hasProperty ("height"))
                    t.height = std::clamp (static_cast<int> (num (v["height"], 0.0)), model::trackHeightMin, model::trackHeightMax);
                if (const auto& lo = v["lock"]; lo.isObject())
                {
                    t.contentLock = true;
                    t.lockedPattern = lo.hasProperty ("pattern") ? idFrom (lo["pattern"]) : model::invalidId;
                    t.lockedAudio = str (lo["file"]);
                }
                if (const auto& fv = v["freeze"]; fv.isObject())
                {
                    t.frozenSignature = static_cast<std::uint64_t> (fv["signature"].toString().getHexValue64());
                    if (const auto* stems = fv["stems"].getArray())
                        for (const auto& sv : *stems)
                        {
                            const auto file = str (sv["file"]);
                            const auto start = num (sv["start"], 0.0);
                            if (! isNumber (sv["channel"]) || file.empty() || ! std::isfinite (start) || start < 0.0
                                || t.frozenStems.size() >= static_cast<size_t> (model::Project::maxMixerChannels))
                                continue;
                            t.frozenStems.push_back ({ static_cast<int> (num (sv["channel"], 0.0)), file, start });
                        }
                    t.frozen = flag (fv["on"], false) && ! t.frozenStems.empty();
                }
                auto clipFrom = [] (const var& cv)
                {
                    model::Clip c;
                    const auto kind = cv["kind"].toString();
                    c.kind = kind == "audio" ? model::ClipKind::audio : kind == "automation" ? model::ClipKind::automation : model::ClipKind::pattern;
                    if (c.kind == model::ClipKind::automation)
                        c.automationId = idFrom (cv["automation"]);
                    c.startBeat = std::max (0.0, num (cv["start"], 0.0));
                    c.lengthBeats = std::max (0.0625, num (cv["length"], 4.0));
                    c.audioFile = str (cv["file"]);
                    c.audioOffsetSeconds = num (cv["offsetSeconds"], 0.0);
                    c.gain = static_cast<float> (juce::jlimit (0.0, 4.0, num (cv["gain"], 1.0)));
                    c.patternId = idFrom (cv["pattern"]);
                    c.patternOffsetBeats = std::max (0.0, num (cv["patternOffset"], 0.0));
                    c.fadeInBeats = num (cv["fadeIn"], 0.0);
                    c.fadeOutBeats = num (cv["fadeOut"], 0.0);
                    c.fadeInShape = model::fadeShapeFromName (str (cv["fadeInShape"]));
                    c.fadeOutShape = model::fadeShapeFromName (str (cv["fadeOutShape"]));
                    c.loop = c.kind == model::ClipKind::audio && flag (cv["loop"], false);
                    c.crossfade = flag (cv["crossfade"], true);
                    c.muted = flag (cv["muted"], false);
                    if (const auto* steps = cv["processing"].getArray(); steps != nullptr && c.kind == model::ClipKind::audio)
                        for (const auto& step : *steps)
                            if (const auto text = str (step); ! text.empty())
                                c.noteProcessing (text.substr (0, 64));
                    if (const auto* clipFx = cv["effects"].getArray(); clipFx != nullptr && c.kind == model::ClipKind::audio)
                    {
                        for (const auto& ev : *clipFx)
                        {
                            if (static_cast<int> (c.effects.size()) >= model::Clip::maxClipEffects)
                                break;
                            model::Effect e;
                            e.type = str (ev["type"]);
                            if (e.type.empty())
                                continue;
                            e.pluginPath = str (ev["plugin"]);
                            if (ev.hasProperty ("pluginState"))
                                e.pluginState = e.isPlugin() ? pluginState (ev["pluginState"])
                                              : e.isRetiredNative() ? retiredOpaqueState (ev["pluginState"])
                                                                    : builtInState (ev["pluginState"]);
                            e.bypassed = flag (ev["bypassed"], false);
                            if (ev.hasProperty ("windowScale") && isNumber (ev["windowScale"]))
                            {
                                const auto sc = static_cast<double> (ev["windowScale"]);
                                if (std::isfinite (sc) && sc > 0.0)
                                    e.windowScale = static_cast<float> (std::clamp (sc, 0.5, 2.0));
                            }
                            e.irPathA = str (ev["irPathA"]);
                            e.irPathB = str (ev["irPathB"]);
                            loadEffectParams (ev["params"], e.params);
                            loadUnknownEffectFields (ev, e.unknownFieldsJson);
                            c.effects.push_back (std::move (e));
                        }
                        if (cv.hasProperty ("fxTailSeconds"))
                            c.fxTailSeconds = std::clamp (num (cv["fxTailSeconds"], 2.0), 0.0, 12.0);
                    }
                    if (c.kind == model::ClipKind::audio && cv.hasProperty ("tempoSource"))
                    {
                        c.sourceBpm = juce::jlimit (0.0, 999.0, num (cv["sourceBpm"], 0.0));
                        c.fittedBpm = juce::jlimit (0.0, 999.0, num (cv["fittedBpm"], 0.0));
                        c.tempoSourceFile = str (cv["tempoSource"]);
                        if (c.sourceBpm < 20.0 || c.tempoSourceFile.empty())
                        {
                            c.sourceBpm = c.fittedBpm = 0.0;
                            c.tempoSourceFile.clear();
                        }
                    }
                    if (c.kind == model::ClipKind::audio && cv["pitchEdit"].isObject())
                    {
                        const auto& pv = cv["pitchEdit"];
                        model::PitchTuneEdit pe;
                        pe.version = std::max (1, static_cast<int> (num (pv["version"], 1.0)));
                        pe.algorithmVersion = std::max (1, static_cast<int> (num (pv["algorithmVersion"], 1.0)));
                        pe.sourceFile = str (pv["sourceFile"]);
                        pe.sourceSize = static_cast<std::int64_t> (static_cast<juce::int64> (pv["sourceSize"]));
                        pe.sourceMtimeMs = static_cast<std::int64_t> (static_cast<juce::int64> (pv["sourceMtimeMs"]));
                        pe.sourceSampleRate = std::clamp (num (pv["sourceSampleRate"], 48000.0), 8000.0, 384000.0);
                        pe.regionStartSec = std::max (0.0, num (pv["regionStartSec"], 0.0));
                        pe.regionEndSec = std::max (pe.regionStartSec, num (pv["regionEndSec"], pe.regionStartSec));
                        pe.editRevision = idFrom (pv["editRevision"]);
                        pe.renderedFile = str (pv["renderedFile"]);
                        pe.sibilanceTrimDb = static_cast<float> (juce::jlimit (-24.0, 6.0, num (pv["sibilanceTrimDb"], 0.0)));
                        pe.breathTrimDb = static_cast<float> (juce::jlimit (-24.0, 6.0, num (pv["breathTrimDb"], 0.0)));
                        if (const auto* narr = pv["notes"].getArray())
                            for (const auto& nv : *narr)
                            {
                                model::PitchTuneNote n;
                                n.id = idFrom (nv["id"]);
                                n.startSec = std::max (0.0, num (nv["startSec"], 0.0));
                                n.endSec = std::max (n.startSec, num (nv["endSec"], n.startSec));
                                n.origMidiCenter = static_cast<float> (juce::jlimit (0.0, 127.0, num (nv["origMidiCenter"], 60.0)));
                                n.centerOffsetCents = static_cast<float> (juce::jlimit (-1200.0, 1200.0, num (nv["centerOffsetCents"], 0.0)));
                                n.driftCorrection = static_cast<float> (juce::jlimit (0.0, 1.0, num (nv["driftCorrection"], 0.0)));
                                n.vibratoScale = static_cast<float> (juce::jlimit (0.0, 2.0, num (nv["vibratoScale"], 1.0)));
                                n.locked = flag (nv["locked"], false);
                                if (nv.hasProperty ("targetStartSec"))
                                    n.targetStartSec = std::max (0.0, num (nv["targetStartSec"], -1.0));
                                if (nv.hasProperty ("targetEndSec"))
                                    n.targetEndSec = std::max (0.0, num (nv["targetEndSec"], -1.0));
                                n.gainDb = static_cast<float> (juce::jlimit (-24.0, 12.0, num (nv["gainDb"], 0.0)));
                                n.formantPreserve = flag (nv["formantPreserve"], true);
                                n.formantShiftSt = static_cast<float> (juce::jlimit (-6.0, 6.0, num (nv["formantShiftSt"], 0.0)));
                                n.addedVibratoCents = static_cast<float> (juce::jlimit (0.0, 60.0, num (nv["addedVibratoCents"], 0.0)));
                                n.addedVibratoHz = static_cast<float> (juce::jlimit (3.5, 8.5, num (nv["addedVibratoHz"], 5.5)));
                                n.rmsDb = static_cast<float> (juce::jlimit (-96.0, 6.0, num (nv["rmsDb"], -18.0)));
                                if (const auto* carr = nv["curveAnchors"].getArray())
                                    for (const auto& pt : *carr)
                                        if (const auto* pair = pt.getArray(); pair != nullptr && pair->size() == 2
                                            && isNumber ((*pair)[0]) && isNumber ((*pair)[1]))
                                            n.curveAnchors.emplace_back (std::max (0.0, static_cast<double> ((*pair)[0])),
                                                                         static_cast<float> (juce::jlimit (0.0, 127.0, static_cast<double> ((*pair)[1]))));
                                if (n.endSec > n.startSec && pe.notes.size() < 4096)
                                    pe.notes.push_back (std::move (n));
                            }
                        if (const auto* sarr = pv["protectedSpans"].getArray())
                            for (const auto& sv : *sarr)
                                if (const auto* pair = sv.getArray(); pair != nullptr && pair->size() == 2
                                    && isNumber ((*pair)[0]) && isNumber ((*pair)[1]))
                                {
                                    const double a = std::max (0.0, static_cast<double> ((*pair)[0]));
                                    const double b = std::max (a, static_cast<double> ((*pair)[1]));
                                    if (b > a && pe.protectedSpans.size() < 2048)
                                        pe.protectedSpans.emplace_back (a, b);
                                }
                        if (! pe.sourceFile.empty())
                            c.pitchEdit = std::move (pe);
                    }
                    if (cv.hasProperty ("colour"))
                        c.colour = colourFrom (cv["colour"], 0);
                    if (cv.hasProperty ("clipGroup"))
                        c.group = idFrom (cv["clipGroup"]);   // only links clips; a fresh id is given below
                    c.clampFades();
                    return c;
                };
                if (const auto* clips = v["clips"].getArray())
                    for (const auto& cv : *clips)
                        t.clips.push_back (clipFrom (cv));
                if (const auto* slots = v["launchSlots"].getArray())
                    for (const auto& sv : *slots)
                    {
                        const auto index = static_cast<int> (num (sv["slot"], -1.0));
                        auto c = clipFrom (sv);
                        c.startBeat = 0.0;
                        c.group = model::invalidId;
                        if (index >= 0 && index < model::launch::slotCount && c.kind != model::ClipKind::automation)
                            t.launchSlots[index] = c;   // checked against the patterns once they are read
                    }

                // Take groups (ids are given out below, once the id counter is known).
                if (const auto* groups = v["takeGroups"].getArray())
                    for (const auto& gv : *groups)
                    {
                        model::TakeGroup g;
                        g.fromBeat = std::max (0.0, num (gv["from"], 0.0));
                        g.toBeat = num (gv["to"], 0.0);
                        if (g.toBeat <= g.fromBeat || t.takeGroups.size() >= 64)
                            continue;
                        if (const auto* takes = gv["takes"].getArray())
                            for (const auto& tv : *takes)
                            {
                                model::Take take;
                                take.name = str (tv["name"]);
                                if (const auto* tclips = tv["clips"].getArray())
                                    for (const auto& cv : *tclips)
                                        take.clips.push_back (clipFrom (cv));
                                if (g.takes.size() < 256)
                                    g.takes.push_back (std::move (take));
                            }
                        if (g.takes.empty())
                            continue;
                        if (const auto* comp = gv["comp"].getArray())
                            for (const auto& sv : *comp)
                                if (const auto* triple = sv.getArray(); triple != nullptr && triple->size() == 3
                                    && isNumber ((*triple)[0]) && isNumber ((*triple)[1]) && isNumber ((*triple)[2]))
                                {
                                    const auto index = static_cast<int> ((*triple)[2]);
                                    if (index < 0 || index >= static_cast<int> (g.takes.size()))
                                        continue;
                                    // The take index rides in takeId until real ids exist.
                                    g.comp.push_back ({ static_cast<double> ((*triple)[0]), static_cast<double> ((*triple)[1]),
                                                        static_cast<model::Id> (index) });
                                }
                        if (const auto* locks = gv["lockedRanges"].getArray())
                            for (const auto& lv : *locks)
                                if (const auto* pair = lv.getArray(); pair != nullptr && pair->size() == 2
                                    && isNumber ((*pair)[0]) && isNumber ((*pair)[1]))
                                {
                                    const double a = static_cast<double> ((*pair)[0]);
                                    const double b = static_cast<double> ((*pair)[1]);
                                    if (b > a)
                                        g.lockedRanges.push_back ({ a, b });
                                }
                        if (const auto* ex = gv["excludedTakes"].getArray())
                            for (const auto& ev : *ex)
                                if (isNumber (ev))
                                {
                                    const int index = static_cast<int> (ev);
                                    if (index >= 0 && index < static_cast<int> (g.takes.size()))
                                        g.excludedTakes.push_back (static_cast<model::Id> (index));
                                }
                        if (const auto* alts = gv["alternateComps"].getArray())
                            for (const auto& av : *alts)
                            {
                                model::CompVersion ver;
                                ver.name = str (av["name"]);
                                if (const auto* acomp = av["comp"].getArray())
                                    for (const auto& sv : *acomp)
                                        if (const auto* triple = sv.getArray(); triple != nullptr && triple->size() == 3
                                            && isNumber ((*triple)[0]) && isNumber ((*triple)[1]) && isNumber ((*triple)[2]))
                                        {
                                            const int index = static_cast<int> ((*triple)[2]);
                                            if (index >= 0 && index < static_cast<int> (g.takes.size()))
                                                ver.comp.push_back ({ static_cast<double> ((*triple)[0]), static_cast<double> ((*triple)[1]),
                                                                      static_cast<model::Id> (index) });
                                        }
                                if (! ver.comp.empty())
                                    g.alternateComps.push_back (std::move (ver));
                            }
                        t.takeGroups.push_back (std::move (g));
                    }
                if (! v.hasProperty ("kind"))
                    p.updateTrackKind (t);   // older songs: the clips say what the track is
                if (! t.holdsClips())
                    t.clips.clear();
                return t;
            };
        auto tracksFrom = [&] (const var& list)
        {
            std::vector<model::Track> read;
            if (const auto* arr = list.getArray())
                for (const auto& v : *arr)
                    read.push_back (trackFrom (v));
            return read;
        };
        p.tracks = tracksFrom (root["tracks"]);

        // Other arrangements (ADR-0072), read with the same rules as the shown one's tracks.
        if (const auto* arr = root["otherArrangements"].getArray())
            for (const auto& v : *arr)
            {
                if (p.otherArrangements.size() + 1 >= model::Project::maxArrangements)
                    break;
                model::Arrangement a;
                a.name = str (v["name"]);
                if (a.name.empty())
                    a.name = "Arrangement " + std::to_string (p.otherArrangements.size() + 2);
                a.loopEnabled = flag (v["loopEnabled"], true);
                a.loopStartBeat = num (v["loopStart"], 0.0);
                a.loopEndBeat = num (v["loopEnd"], 16.0);
                a.tracks = tracksFrom (v["tracks"]);
                if (const auto* markers = v["markers"].getArray())
                    for (const auto& mv : *markers)
                    {
                        const auto beat = num (mv["beat"], 0.0);
                        if (std::isfinite (beat) && a.markers.size() < model::Project::maxMarkers)
                            a.markers.push_back ({ model::invalidId, std::clamp (beat, 0.0, 1.0e6), str (mv["name"]) });
                    }
                p.otherArrangements.push_back (std::move (a));
            }
        if (root.hasProperty ("arrangementName") && ! str (root["arrangementName"]).empty())
            p.arrangementName = str (root["arrangementName"]);
        p.arrangementIndex = std::clamp (static_cast<int> (num (root["arrangementIndex"], 0.0)), 0,
                                         static_cast<int> (p.otherArrangements.size()));

        // Runs `fix` on the shown tracks and on each stored arrangement's (swapped in, so the
        // track lookups see the right list).
        auto everyArrangement = [&p] (const std::function<void()>& fix)
        {
            fix();
            for (auto& a : p.otherArrangements)
            {
                std::swap (p.tracks, a.tracks);
                fix();
                std::swap (p.tracks, a.tracks);
            }
        };

        // Folder links must point at a folder track, and never round in a circle.
        everyArrangement ([&p]
        {
            for (auto& t : p.tracks)
            {
                const auto* f = t.folder != model::invalidId ? p.findTrack (t.folder) : nullptr;
                if (f == nullptr || f->kind != model::TrackKind::folder || f->id == t.id)
                    t.folder = model::invalidId;
            }
            for (auto& t : p.tracks)
                if (t.folder != model::invalidId && p.isInside (*p.findTrack (t.folder), t.id))
                    t.folder = model::invalidId;
        });

        if (const auto* arr = root["mixer"].getArray())
            for (const auto& v : *arr)
                p.mixer.push_back (channelFromVar (v, true));

        if (p.mixer.empty())
            p.mixer.push_back ({ "Master", 1.0f, 0.0f, false, false, {}, {}, 0 });
        if (p.mixer.size() > static_cast<size_t> (model::Project::maxMixerChannels))
            p.mixer.resize (static_cast<size_t> (model::Project::maxMixerChannels));

        // Clip ids are not stored; give every clip and note a fresh id.
        p.setNextId (std::max (maxId + 1, idFrom (root["nextId"])));
        everyArrangement ([&p]
        {
        std::map<model::Id, model::Id> clipGroups;   // stored group -> fresh id
        for (auto& t : p.tracks)
        {
            for (auto it = t.launchSlots.begin(); it != t.launchSlots.end();)
            {
                if (! t.holdsClips() || ! model::launch::canHold (p, it->second))
                {
                    it = t.launchSlots.erase (it);
                    continue;
                }
                it->second.id = p.newId();
                ++it;
            }
            for (auto& c : t.clips)
            {
                c.id = p.newId();
                for (auto& fx : c.effects)
                    fx.id = p.newId();
                if (c.group != model::invalidId)
                {
                    auto [it, added] = clipGroups.try_emplace (c.group, model::invalidId);
                    if (added)
                        it->second = p.newId();
                    c.group = it->second;
                }
            }
            for (auto& g : t.takeGroups)
            {
                g.id = p.newId();
                for (auto& take : g.takes)
                {
                    take.id = p.newId();
                    for (auto& c : take.clips)
                        c.id = p.newId();
                }
                for (auto& seg : g.comp)
                    seg.takeId = g.takes[static_cast<size_t> (seg.takeId)].id;
                for (auto& exId : g.excludedTakes)
                    exId = g.takes[static_cast<size_t> (exId)].id;
                for (auto& alt : g.alternateComps)
                {
                    alt.id = p.newId();
                    for (auto& seg : alt.comp)
                        seg.takeId = g.takes[static_cast<size_t> (seg.takeId)].id;
                }
                if (g.comp.empty())
                    g.comp = { { g.fromBeat, g.toBeat, g.takes.back().id } };
            }
        }
        });
        for (auto& a : p.otherArrangements)
            for (auto& m : a.markers)
                m.id = p.newId();
        for (auto& m : p.mixer)
            for (auto& e : m.effects)
                e.id = p.newId();
        // Routing that points outside the loaded mixer falls back to the master.
        const auto channels = static_cast<int> (p.mixer.size());
        for (auto& m : p.mixer)
        {
            if (m.output < 0 || m.output >= channels) m.output = 0;
            for (auto& e : m.effects)
                if (e.sidechain >= channels) e.sidechain = -1;
            m.sends.erase (std::remove_if (m.sends.begin(), m.sends.end(),
                                           [channels] (const model::Send& sd) { return sd.target <= 0 || sd.target >= channels; }),
                           m.sends.end());
        }
        for (auto& pat : p.patterns)
            for (auto& [inst, list] : pat.notes)
                for (auto& n : list)
                    n.id = p.newId();

        // Automation (version 3). Lanes whose channel or effect is missing are dropped.
        if (const auto* arr = root["automation"].getArray())
            for (const auto& v : *arr)
            {
                if (p.automation.size() >= model::Project::maxAutomationLanes)
                    break;
                model::AutomationLane l;
                const auto target = v["target"].toString();
                l.target = target == "pan" ? model::AutomationTarget::pan
                         : target == "effect" ? model::AutomationTarget::effectParam
                         : target == "sendLevel" ? model::AutomationTarget::sendLevel
                                                 : model::AutomationTarget::volume;
                if (target != "volume" && target != "pan" && target != "effect" && target != "sendLevel")
                    continue;
                l.channel = static_cast<int> (num (v["channel"], -1.0));
                if (l.channel < 0 || l.channel >= channels)
                    continue;
                if (l.target == model::AutomationTarget::sendLevel)
                {
                    l.sendTarget = static_cast<int> (num (v["sendTarget"], -1.0));
                    if (l.channel <= 0 || l.sendTarget <= 0 || l.sendTarget >= channels || l.sendTarget == l.channel)
                        continue;
                    const auto& sends = p.mixer[static_cast<size_t> (l.channel)].sends;
                    if (std::none_of (sends.begin(), sends.end(), [&l] (const model::Send& s) { return s.target == l.sendTarget; }))
                        continue;
                }
                if (l.target == model::AutomationTarget::effectParam)
                {
                    const auto index = static_cast<int> (num (v["effect"], -1.0));
                    const auto& chain = p.mixer[static_cast<size_t> (l.channel)].effects;
                    if (index < 0 || index >= static_cast<int> (chain.size()))
                        continue;
                    l.effectId = chain[static_cast<size_t> (index)].id;
                    l.param = str (v["param"]);
                    if (l.param.empty())
                        continue;
                    l.label = str (v["label"]).substr (0, 128);
                }
                l.enabled = flag (v["enabled"], true);
                l.mode = model::automationModeFromName (str (v["mode"]));
                l.rows = juce::jlimit (1, 3, static_cast<int> (num (v["rows"], 1.0)));
                if (const auto height = num (v["height"], 0.0); std::isfinite (height) && height > 0.0)
                    l.height = static_cast<int> (std::clamp (height, static_cast<double> (model::laneHeightMin), static_cast<double> (model::laneHeightMax)));
                if (const auto trim = num (v["trim"], 0.0); std::isfinite (trim))
                    l.trim = std::clamp (static_cast<float> (trim), -model::AutomationLane::maxTrimDb, model::AutomationLane::maxTrimDb);
                if (const auto* pts = v["points"].getArray())
                    for (const auto& pv : *pts)
                        if (const auto* pair = pv.getArray(); pair != nullptr && (pair->size() == 2 || pair->size() == 3)
                            && isNumber ((*pair)[0]) && isNumber ((*pair)[1])
                            && l.points.size() < model::AutomationLane::maxPoints)
                        {
                            const auto beat = static_cast<double> ((*pair)[0]);
                            const auto value = static_cast<double> ((*pair)[1]);
                            const auto curve = pair->size() == 3 && isNumber ((*pair)[2]) ? static_cast<double> ((*pair)[2]) : 0.0;
                            if (std::isfinite (beat) && std::isfinite (value) && std::isfinite (curve))
                                l.points.push_back ({ std::max (0.0, beat), static_cast<float> (value),
                                                      static_cast<float> (juce::jlimit (-1.0, 1.0, curve)) });
                        }
                l.sortPoints();
                readShapes (v, l.points);
                if (const auto length = num (v["length"], 0.0); std::isfinite (length) && length > 0.0)
                {
                    const auto start = num (v["start"], 0.0);
                    l.startBeat = std::isfinite (start) ? juce::jlimit (0.0, 65536.0, start) : 0.0;
                    l.lengthBeats = juce::jlimit (0.25, 65536.0, length);
                }
                if (p.findLaneFor (l.target, l.channel, l.effectId, l.param, l.sendTarget) != nullptr)
                    continue;   // one lane per control
                l.id = p.newId();
                p.automation.push_back (std::move (l));
            }

        // Automation clips' curves (ADR-0085). A curve whose effect is gone keeps its clips but
        // drives nothing (channel -1); clips whose curve is missing are dropped.
        if (const auto* arr = root["automationClips"].getArray())
        {
            model::Id highest = 0;
            for (const auto& v : *arr)
            {
                if (p.automationClips.size() >= model::Project::maxAutomationClips)
                    break;
                model::AutomationClip a;
                a.id = idFrom (v["id"]);
                if (a.id == model::invalidId || p.findAutomationClip (a.id) != nullptr)
                    continue;
                const auto target = v["target"].toString();
                if (target != "volume" && target != "pan" && target != "effect" && target != "sendLevel")
                    continue;
                a.target = target == "pan" ? model::AutomationTarget::pan
                         : target == "effect" ? model::AutomationTarget::effectParam
                         : target == "sendLevel" ? model::AutomationTarget::sendLevel
                                                 : model::AutomationTarget::volume;
                a.name = str (v["name"]).substr (0, 128);
                if (v.hasProperty ("colour"))
                    a.colour = colourFrom (v["colour"], 0);
                a.channel = static_cast<int> (num (v["channel"], -1.0));
                if (a.channel < 0 || a.channel >= channels)
                    a.channel = -1;
                if (a.target == model::AutomationTarget::sendLevel)
                {
                    a.sendTarget = static_cast<int> (num (v["sendTarget"], -1.0));
                    bool ok = false;
                    if (a.channel > 0 && a.sendTarget > 0 && a.sendTarget < channels && a.sendTarget != a.channel)
                    {
                        const auto& sends = p.mixer[static_cast<size_t> (a.channel)].sends;
                        ok = std::any_of (sends.begin(), sends.end(), [&a] (const model::Send& s) { return s.target == a.sendTarget; });
                    }
                    if (! ok)
                    {
                        a.channel = -1;
                        a.sendTarget = -1;
                    }
                }
                if (a.target == model::AutomationTarget::effectParam)
                {
                    a.param = str (v["param"]);
                    const auto index = static_cast<int> (num (v["effect"], -1.0));
                    if (a.channel >= 0)
                    {
                        const auto& chain = p.mixer[static_cast<size_t> (a.channel)].effects;
                        if (index >= 0 && index < static_cast<int> (chain.size()))
                            a.effectId = chain[static_cast<size_t> (index)].id;
                        else
                            a.channel = -1;
                    }
                }
                a.label = str (v["label"]).substr (0, 128);
                a.lengthBeats = juce::jlimit (0.25, 65536.0, num (v["length"], 16.0));
                if (const auto* pts = v["points"].getArray())
                    for (const auto& pv : *pts)
                        if (const auto* pair = pv.getArray(); pair != nullptr && (pair->size() == 2 || pair->size() == 3)
                            && isNumber ((*pair)[0]) && isNumber ((*pair)[1]) && a.points.size() < model::AutomationClip::maxPoints)
                        {
                            const auto beat = static_cast<double> ((*pair)[0]);
                            const auto value = static_cast<double> ((*pair)[1]);
                            const auto curve = pair->size() == 3 && isNumber ((*pair)[2]) ? static_cast<double> ((*pair)[2]) : 0.0;
                            if (std::isfinite (beat) && std::isfinite (value) && std::isfinite (curve))
                                a.points.push_back ({ juce::jlimit (0.0, a.lengthBeats, beat), static_cast<float> (value),
                                                      static_cast<float> (juce::jlimit (-1.0, 1.0, curve)) });
                        }
                std::stable_sort (a.points.begin(), a.points.end(),
                                  [] (const model::AutomationPoint& x, const model::AutomationPoint& y) { return x.beat < y.beat; });
                readShapes (v, a.points);
                if (a.points.empty())
                    continue;
                highest = std::max (highest, a.id);
                p.automationClips.push_back (std::move (a));
            }
            if (highest >= p.peekNextId())
                p.setNextId (highest + 1);
        }
        model::arrangements::forEachTrack (p, [&p] (model::Track& t)
        {
            t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(), [&p] (const model::Clip& c)
                                           { return c.kind == model::ClipKind::automation && p.findAutomationClip (c.automationId) == nullptr; }),
                           t.clips.end());
        });

        // Looper
        if (const auto& lo = root["looper"]; lo.isObject())
        {
            p.looper.recordBars = std::clamp (static_cast<int> (num (lo["recordBars"], 2.0)), 0, model::Looper::maxRecordBars);
            const auto q = lo["quantize"].toString();
            p.looper.quantize = q == "beat" ? model::LaunchQuantize::beat : q == "off" ? model::LaunchQuantize::off
                              : q == "loop" ? model::LaunchQuantize::loop : model::LaunchQuantize::bar;
            p.looper.bankSize = static_cast<int> (num (lo["bankSize"], 16.0)) == 8 ? 8 : 16;
            p.looper.hearInput = flag (lo["hearInput"], false);
            p.looper.capturePerformance = flag (lo["capturePerformance"], true);
            p.looper.firstLoopSetsTempo = flag (lo["firstLoopSetsTempo"], false);
            if (const auto* pads = lo["pads"].getArray())
                for (const auto& v : *pads)
                {
                    const auto index = static_cast<int> (num (v["index"], -1.0));
                    if (index < 0 || index >= model::Looper::numPads)
                        continue;
                    auto& pad = p.looper.pads[static_cast<size_t> (index)];
                    pad.name = str (v["name"]);
                    pad.audioFile = str (v["file"]);
                    const auto length = num (v["lengthBeats"], 0.0);
                    pad.lengthBeats = std::isfinite (length) ? std::clamp (length, 0.0, 4.0 * 64.0) : 0.0;
                    const auto gain = num (v["gain"], 1.0);
                    pad.gain = std::isfinite (gain) ? static_cast<float> (std::clamp (gain, 0.0, 2.0)) : 1.0f;
                    pad.mixerChannel = static_cast<int> (num (v["channel"], 0.0));
                    if (pad.mixerChannel < 0 || pad.mixerChannel >= channels)
                        pad.mixerChannel = 0;
                    pad.group = std::clamp (static_cast<int> (num (v["group"], 0.0)), 0, model::LooperPad::numGroups);
                    pad.oneShot = flag (v["oneShot"], false);
                    auto readLayers = [&] (const var& arr, std::vector<std::string>& out)
                    {
                        if (const auto* a = arr.getArray())
                            for (const auto& f : *a)
                                if (out.size() < model::LooperPad::maxLayers && f.isString() && f.toString().isNotEmpty())
                                    out.push_back (f.toString().toStdString());
                    };
                    readLayers (v["undoLayers"], pad.undoLayers);
                    readLayers (v["redoLayers"], pad.redoLayers);
                }
        }

        // Markers
        if (const auto* arr = root["markers"].getArray())
            for (const auto& v : *arr)
            {
                const auto beat = num (v["beat"], 0.0);
                if (std::isfinite (beat))
                    p.addMarker (std::clamp (beat, 0.0, 1.0e6), str (v["name"]));
            }

        // Chord lane (ADR-0070). Values out of range fall back to their defaults.
        if (const auto* arr = root["chords"].getArray())
            for (const auto& v : *arr)
            {
                if (p.chords.size() >= model::Project::maxChords)
                    break;
                const auto beat = num (v["beat"], 0.0);
                const auto length = num (v["length"], 4.0);
                if (! std::isfinite (beat) || ! std::isfinite (length) || length <= 0.0)
                    continue;
                const auto c = chordFromVar (v);
                (void) model::harmony::placeChord (p, c, std::clamp (beat, 0.0, 1.0e6), std::clamp (length, 1.0 / 16.0, 1.0e4));
            }
        if (const auto* arr = root["chordParts"].getArray())
            for (const auto& v : *arr)
            {
                model::ChordPart part;
                part.pattern = idFrom (v["pattern"]);
                part.instrument = idFrom (v["instrument"]);
                part.style = static_cast<int> (num (v["style"], 0)) == 1 ? 1 : 0;
                part.signature = static_cast<std::uint64_t> (v["signature"].toString().getHexValue64());
                if (p.findPattern (part.pattern) != nullptr && p.findInstrument (part.instrument) != nullptr)
                    p.chordParts.push_back (part);
            }
        p.chordLaneShown = flag (root["chordLaneShown"], false);
        // Key changes (ADR-0074): unknown keys, beat 0 and extras past the limit are dropped.
        if (const auto* arr = root["keyChanges"].getArray())
            for (const auto& v : *arr)
            {
                if (p.keyChanges.size() >= model::Project::maxKeyChanges)
                    break;
                const auto beat = num (v["beat"], 0.0);
                const auto key = model::scale::parseSongKey (str (v["key"]));
                if (! std::isfinite (beat) || beat <= 1.0e-3 || beat > 1.0e6 || ! key)
                    continue;
                if (model::harmony::keyChangeAt (p, beat) != nullptr)
                    continue;
                p.keyChanges.push_back ({ p.newId(), beat, model::scale::songKeyText (*key) });
            }
        std::stable_sort (p.keyChanges.begin(), p.keyChanges.end(),
                          [] (const model::KeyChange& a, const model::KeyChange& b) { return a.beat < b.beat; });
        // Lyrics (ADR-0076): bad times are skipped; placeLine trims overlaps and long text.
        if (const auto* arr = root["lyrics"].getArray())
            for (const auto& v : *arr)
            {
                if (p.lyrics.size() >= model::Project::maxLyricLines)
                    break;
                const auto beat = num (v["beat"], 0.0);
                const auto length = num (v["length"], 4.0);
                if (! std::isfinite (beat) || ! std::isfinite (length) || length <= 0.0)
                    continue;
                (void) model::lyrics::placeLine (p, beat, length, str (v["text"]));
            }
        p.lyricsLaneShown = flag (root["lyricsLaneShown"], false);
        // Pattern memberships naming instruments the song no longer has are cleaned, never widened.
        for (auto& pat : p.patterns)
            if (pat.members)
                pat.members->erase (std::remove_if (pat.members->begin(), pat.members->end(),
                                                    [&p] (model::Id id) { return p.findInstrument (id) == nullptr; }),
                                    pat.members->end());
        if (const auto& sheet = root["lyricsSheet"]; sheet.isObject())
        {
            // Loading is not an edit: the lock gate applies to user changes, not to the saved state.
            p.lyricsSheet.text = model::lyrics::cleanSheet (str (sheet["text"]));
            p.lyricsSheet.locked = flag (sheet["locked"], false);
        }
        if (const auto* list = root["lyricAlignments"].getArray())
            for (const auto& av : *list)
            {
                model::LyricAlignment a;
                a.instrument = idFrom (av["instrument"]);
                a.pattern = idFrom (av["pattern"]);
                a.clip = av["clip"].isVoid() ? model::invalidId : idFrom (av["clip"]);
                a.sheetHash = static_cast<std::uint64_t> (av["sheetHash"].toString().getHexValue64());
                if (p.findInstrument (a.instrument) == nullptr || p.findPattern (a.pattern) == nullptr)
                    continue;   // nothing to attach to
                const auto* pat = p.findPattern (a.pattern);
                const auto it = pat->notes.find (a.instrument);
                const std::vector<model::Note>* list = it != pat->notes.end() ? &it->second : nullptr;
                if (const auto* syl = av["syllables"].getArray())
                    for (const auto& sv : *syl)
                    {
                        // The note at the saved position, if it still has the saved start and key;
                        // otherwise the syllable stays unattached (shown as needing review), never moved.
                        model::Id note = model::invalidId;
                        const auto index = static_cast<int> (num (sv["i"], -1));
                        if (list != nullptr && index >= 0 && index < static_cast<int> (list->size()))
                        {
                            const auto& n = (*list)[static_cast<size_t> (index)];
                            if (std::abs (n.startBeat - num (sv["start"], -1.0)) < 1.0e-6 && n.key == static_cast<int> (num (sv["key"], -1)))
                                note = n.id;
                        }
                        a.syllables.push_back ({ note, str (sv["t"]), flag (sv["h"], false), flag (sv["x"], false) });
                    }
                p.lyricAlignments.push_back (std::move (a));
            }
        {
            const auto sync = root["launchSync"].toString();
            p.launchSync = sync == "beat" ? model::LaunchQuantize::beat : sync == "off" ? model::LaunchQuantize::off : model::LaunchQuantize::bar;
            p.keepPerformance = flag (root["keepPerformance"], true);
        }
        if (auto* fallbacks = root["articulationFallbacks"].getDynamicObject())
            for (const auto& prop : fallbacks->getProperties())
                if (prop.value.isString() && p.articulationFallbacks.size() < 4096)
                    p.articulationFallbacks[prop.name.toString().toStdString()] = prop.value.toString().toStdString();
        if (const auto* arr = root["trackGroups"].getArray())
            for (const auto& v : *arr)
            {
                if (p.trackGroups.size() >= 256)
                    break;
                model::TrackGroup g;
                g.id = track (idFrom (v["id"]));
                if (g.id == model::invalidId)
                    continue;
                g.name = str (v["name"]);
                const auto bus = static_cast<int> (num (v["bus"], -1.0));
                g.bus = bus > 0 && bus < static_cast<int> (p.mixer.size()) ? bus : -1;
                g.folder = v.hasProperty ("folder") ? idFrom (v["folder"]) : model::invalidId;
                g.linkControls = flag (v["linkControls"], true);
                g.linkEdits = flag (v["linkEdits"], true);
                p.trackGroups.push_back (std::move (g));
            }
        (void) model::groups::tidy (p);   // members that name no group, groups under two tracks

        if (const auto* arr = root["vcas"].getArray())
            for (const auto& v : *arr)
            {
                if (p.vcas.size() >= model::Project::maxVcas)
                    break;
                model::Vca vca;
                vca.id = track (idFrom (v["id"]));
                if (vca.id == model::invalidId)
                    vca.id = p.newId();
                vca.name = str (v["name"]);
                vca.gain = static_cast<float> (juce::jlimit (0.0, static_cast<double> (model::Vca::maxGain), num (v["gain"], 1.0)));
                vca.muted = flag (v["muted"], false);
                if (const auto* chs = v["channels"].getArray())
                    for (const auto& cv : *chs)
                    {
                        const auto ch = static_cast<int> (num (cv, -1.0));
                        if (ch > 0 && ch < static_cast<int> (p.mixer.size())
                            && std::find (vca.channels.begin(), vca.channels.end(), ch) == vca.channels.end())
                            vca.channels.push_back (ch);
                    }
                p.vcas.push_back (std::move (vca));
            }
        if (const auto* arr = root["mixSnapshots"].getArray())
            for (const auto& v : *arr)
            {
                if (p.mixSnapshots.size() >= model::Project::maxMixSnapshots)
                    break;
                model::MixSnapshot snap;
                snap.id = track (idFrom (v["id"]));
                if (snap.id == model::invalidId || p.findMixSnapshot (snap.id) != nullptr)
                    snap.id = p.newId();
                snap.name = str (v["name"]).substr (0, 128);
                if (snap.name.empty())
                    snap.name = "Snapshot " + std::to_string (p.mixSnapshots.size() + 1);
                if (const auto* chs = v["channels"].getArray())
                    for (const auto& cv : *chs)
                    {
                        const auto ch = static_cast<int> (num (cv["channel"], -1.0));
                        if (ch < 0 || ch >= channels)
                            continue;
                        model::MixSnapshotChannel sc;
                        sc.channel = ch;
                        sc.volume = finite (juce::jlimit (0.0, 1.25, num (cv["volume"], 0.8)), 0.8);
                        sc.pan = finite (juce::jlimit (-1.0, 1.0, num (cv["pan"], 0.0)), 0.0);
                        sc.muted = flag (cv["muted"], false);
                        sc.solo = flag (cv["solo"], false);
                        sc.mono = flag (cv["mono"], false);
                        sc.effectsOn = flag (cv["effectsOn"], true);
                        if (const auto& eq = cv["eq"]; eq.isObject())
                        {
                            model::ChannelEq d;
                            sc.eq.lowFreq = finite (num (eq["lowFreq"], d.lowFreq), d.lowFreq);
                            sc.eq.lowGain = finite (num (eq["lowGain"], 0.0), 0.0);
                            sc.eq.midFreq = finite (num (eq["midFreq"], d.midFreq), d.midFreq);
                            sc.eq.midGain = finite (num (eq["midGain"], 0.0), 0.0);
                            sc.eq.midWidth = finite (num (eq["midWidth"], d.midWidth), d.midWidth);
                            sc.eq.highFreq = finite (num (eq["highFreq"], d.highFreq), d.highFreq);
                            sc.eq.highGain = finite (num (eq["highGain"], 0.0), 0.0);
                            sc.eq.clamp();
                        }
                        sc.invertPolarity = flag (cv["invertPolarity"], false);
                        sc.separation = finite (juce::jlimit (-1.0, 1.0, num (cv["separation"], 0.0)), 0.0);
                        sc.swapSides = flag (cv["swapSides"], false);
                        sc.delayMs = finite (juce::jlimit (0.0, static_cast<double> (model::MixerChannel::maxDelayMs), num (cv["delayMs"], 0.0)), 0.0);
                        if (const auto* sends = cv["sends"].getArray())
                            for (const auto& sv : *sends)
                            {
                                const auto tgt = static_cast<int> (num (sv["target"], 0.0));
                                if (tgt > 0 && tgt < channels && tgt != ch
                                    && static_cast<int> (sc.sends.size()) < model::MixerChannel::maxSends)
                                    sc.sends.push_back ({ tgt,
                                                          finite (juce::jlimit (0.0, static_cast<double> (model::Send::maxLevel), num (sv["level"], 0.5)), 0.5),
                                                          flag (sv["preFader"], false),
                                                          flag (sv["muted"], false),
                                                          flag (sv["inverted"], false) });
                            }
                        if (const auto* bypasses = cv["effectBypassed"].getArray())
                            for (const auto& bv : *bypasses)
                                if (static_cast<int> (sc.effectBypassed.size()) < model::MixerChannel::maxEffects)
                                    sc.effectBypassed.push_back (flag (bv, false));
                        snap.channels.push_back (std::move (sc));
                    }
                p.mixSnapshots.push_back (std::move (snap));
            }
        if (maxId + 1 > p.peekNextId())
            p.setNextId (maxId + 1);

        if (const auto* guides = root["guideTicks"].getDynamicObject())
            for (const auto& prop : guides->getProperties())
                if (const auto* ids = prop.value.getArray(); ids != nullptr && p.guideTicks.size() < 256)
                {
                    auto& steps = p.guideTicks[prop.name.toString().toStdString()];
                    for (const auto& id : *ids)
                        if (id.isString() && steps.size() < 256)
                            steps.push_back (id.toString().toStdString());
                }
        {
            const auto t = num (root["transpose"], 0.0);
            p.transpose = std::isfinite (t) ? std::clamp (static_cast<int> (std::lround (t)), -model::Project::maxTranspose, model::Project::maxTranspose) : 0;
        }

        if (const auto* arr = root["tempoPoints"].getArray())
            for (const auto& v : *arr)
            {
                const auto beat = num (v["beat"], 0.0);
                const auto bpm = num (v["bpm"], 0.0);
                if (std::isfinite (beat) && std::isfinite (bpm) && bpm > 0.0)
                    (void) p.setTempoPoint (std::clamp (beat, 0.0, 1.0e6), bpm);   // drops beat 0 and extras past the limit
            }

        if (const auto& vo = root["video"]; vo.isObject() && str (vo["file"]).size() > 0)
        {
            model::VideoAttachment v;
            v.file = str (vo["file"]);
            const auto finite = [] (double x, double lo, double hi) { return std::isfinite (x) ? std::clamp (x, lo, hi) : lo; };
            v.startSeconds = finite (num (vo["start"], 0.0), -86400.0, 86400.0);
            v.laneShown = flag (vo["laneShown"], true);
            v.playerShown = flag (vo["playerShown"], true);
            v.durationSeconds = finite (num (vo["duration"], 0.0), 0.0, 86400.0);
            v.width = static_cast<int> (finite (num (vo["width"], 0.0), 0.0, 16384.0));
            v.height = static_cast<int> (finite (num (vo["height"], 0.0), 0.0, 16384.0));
            v.fps = finite (num (vo["fps"], 0.0), 0.0, 1000.0);
            p.video = v;
        }

        // Routing workspace view state (v5.1, optional; malformed/unsupported entries fall back safely).
        if (const auto& rvo = root["routingView"]; rvo.isObject())
        {
            const int rvVer = static_cast<int> (num (rvo["version"], 1.0));
            if (rvVer >= 1 && rvVer <= 1)
            {
                auto& rv = p.routingView;
                rv.version = rvVer;
                rv.matrixMode = flag (rvo["matrixMode"], false);
                rv.labelMode = model::routingLabelModeFromName (str (rvo["labelMode"]));
                rv.groupByRole = flag (rvo["groupByRole"], false);
                rv.maximizedRequested = flag (rvo["maximizedRequested"], false);
                if (flag (rvo["hasSavedCamera"], false) && isNumber (rvo["zoom"]) && isNumber (rvo["centerX"]) && isNumber (rvo["centerY"]))
                {
                    const auto z = static_cast<double> (rvo["zoom"]);
                    const auto cx = static_cast<double> (rvo["centerX"]);
                    const auto cy = static_cast<double> (rvo["centerY"]);
                    if (std::isfinite (z) && std::isfinite (cx) && std::isfinite (cy))
                    {
                        rv.hasSavedCamera = true;
                        rv.zoom = static_cast<float> (juce::jlimit (0.15, 2.5, z));
                        rv.centerX = static_cast<float> (juce::jlimit (-100000.0, 100000.0, cx));
                        rv.centerY = static_cast<float> (juce::jlimit (-100000.0, 100000.0, cy));
                    }
                }
                rv.matrixScrollX = juce::jlimit (0, 100000, static_cast<int> (num (rvo["matrixScrollX"], 0.0)));
                rv.matrixScrollY = juce::jlimit (0, 100000, static_cast<int> (num (rvo["matrixScrollY"], 0.0)));
                if (flag (rvo["rackPlaced"], false) && isNumber (rvo["rackX"]) && isNumber (rvo["rackY"]))
                {
                    const auto rx = static_cast<double> (rvo["rackX"]);
                    const auto ry = static_cast<double> (rvo["rackY"]);
                    if (std::isfinite (rx) && std::isfinite (ry))
                    {
                        rv.rackPlaced = true;
                        rv.rackX = static_cast<float> (juce::jlimit (-100000.0, 100000.0, rx));
                        rv.rackY = static_cast<float> (juce::jlimit (-100000.0, 100000.0, ry));
                    }
                }
                rv.rackLocked = flag (rvo["rackLocked"], false);
                if (const auto* dests = rvo["destinations"].getArray())
                    for (const auto& dv : *dests)
                    {
                        if (! dv.isObject() || rv.destinations.size() >= 64)
                            continue;
                        model::RoutingDestinationLayout d;
                        d.id = str (dv["id"]).substr (0, 32);
                        d.pairIndex = static_cast<int> (num (dv["pairIndex"], -1.0));
                        if (d.pairIndex < 0)
                        {
                            if (d.id == "master")
                                d.pairIndex = 0;
                            else if (d.id.rfind ("pair:", 0) == 0)
                                d.pairIndex = juce::String (d.id.substr (5)).getIntValue();
                        }
                        if (d.pairIndex < 0 || d.pairIndex > 32 || d.pairIndex == 1)
                            continue;
                        if (d.id.empty())
                            d.id = d.pairIndex == 0 ? "master" : ("pair:" + std::to_string (d.pairIndex));
                        if (flag (dv["placed"], false) && isNumber (dv["x"]) && isNumber (dv["y"]))
                        {
                            const auto dx = static_cast<double> (dv["x"]);
                            const auto dy = static_cast<double> (dv["y"]);
                            if (std::isfinite (dx) && std::isfinite (dy))
                            {
                                d.placed = true;
                                d.x = static_cast<float> (juce::jlimit (-100000.0, 100000.0, dx));
                                d.y = static_cast<float> (juce::jlimit (-100000.0, 100000.0, dy));
                            }
                        }
                        d.attached = flag (dv["attached"], true);
                        d.locked = flag (dv["locked"], false);
                        rv.destinations.push_back (std::move (d));
                    }
                if (const auto* grps = rvo["groups"].getArray())
                    for (const auto& gv : *grps)
                    {
                        if (! gv.isObject() || rv.groups.size() >= 64)
                            continue;
                        model::RoutingVisualGroup g;
                        g.id = str (gv["id"]).substr (0, 64);
                        g.name = str (gv["name"]).substr (0, 128);
                        if (g.id.empty())
                            continue;
                        if (g.name.empty())
                            g.name = "Group";
                        g.isAutoFamily = flag (gv["isAutoFamily"], false);
                        if (g.isAutoFamily)
                            g.family = model::roleFamilyFromId (str (gv["family"]));
                        if (const auto* mems = gv["members"].getArray())
                            for (const auto& mv : *mems)
                                if (g.memberKeys.size() < static_cast<size_t> (model::mixerChannelLimit))
                                    if (const auto key = idFrom (mv); key != 0)
                                        g.memberKeys.push_back (key);
                        g.collapsed = flag (gv["collapsed"], false);
                        g.locked = flag (gv["locked"], false);
                        if (isNumber (gv["x"]) && isNumber (gv["y"]))
                        {
                            const auto gx = static_cast<double> (gv["x"]);
                            const auto gy = static_cast<double> (gv["y"]);
                            if (std::isfinite (gx) && std::isfinite (gy))
                            {
                                g.x = static_cast<float> (juce::jlimit (-100000.0, 100000.0, gx));
                                g.y = static_cast<float> (juce::jlimit (-100000.0, 100000.0, gy));
                            }
                        }
                        rv.groups.push_back (std::move (g));
                    }
            }
        }
        model::sanitizeRoutingLayout (p);

        // Comp pieces are not stored: build them from the takes.
        everyArrangement ([&p]
        {
            std::vector<std::pair<model::Id, model::Id>> groups;
            for (const auto& t : p.tracks)
                for (const auto& g : t.takeGroups)
                    groups.emplace_back (t.id, g.id);
            for (const auto& [trackId, groupId] : groups)
                model::rebuildComp (p, trackId, groupId);
        });

        if (extras != nullptr)
        {
            auto found = obj();
            for (const auto* key : extraKeys)
                if (root.hasProperty (key))
                    set (found, key, root[key]);
            *extras = found;
        }

        out = std::move (p);
        return core::Result::success();
    }

    namespace
    {
        bool isSafeRelativePath (const juce::String& path)
        {
            if (path.isEmpty() || juce::File::isAbsolutePath (path) || path.containsChar (':'))
                return false;
            for (const auto& part : juce::StringArray::fromTokens (path.replaceCharacter ('\\', '/'), "/", {}))
                if (part == "..")
                    return false;
            return true;
        }
    }

    core::Result saveProject (const model::Project& p, const juce::File& file, const juce::var& extras)
    {
        // Store media paths inside the song's folder as portable relative paths (ADR-0128, audit M3).
        auto portable = p;
        portable.clearListeners();
        const auto baseDir = file.getParentDirectory();
        if (baseDir != juce::File())
            model::files::forEachPath (portable, [&baseDir] (std::string& path)
            {
                const auto text = utf8 (path);
                if (! juce::File::isAbsolutePath (text))
                    return;
                const juce::File f (text);
                if (f.isAChildOf (baseDir))
                    path = f.getRelativePathFrom (baseDir).replaceCharacter ('\\', '/').toStdString();
            });

        // Write to a temporary file first so a crash never leaves a half-written song.
        juce::TemporaryFile temp (file);
        if (! temp.getFile().replaceWithText (projectToJson (portable, extras), false, false, "\n"))
            return core::Result::failure ("Could not write " + file.getFullPathName().toStdString());
        if (! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Could not replace " + file.getFullPathName().toStdString());
        return core::Result::success();
    }

    core::Result loadProject (const juce::File& file, model::Project& out, juce::var* extras)
    {
        if (! file.existsAsFile())
            return core::Result::failure ("File not found: " + file.getFullPathName().toStdString());
        const auto r = projectFromJson (file.loadFileAsString(), out, extras);
        if (r.failed())
            return r;
        // Resolve relative media paths against the song file's folder (ADR-0128, audit M3).
        const auto baseDir = file.getParentDirectory();
        if (baseDir != juce::File())
            model::files::forEachPath (out, [&baseDir] (std::string& path)
            {
                const auto text = utf8 (path);
                if (isSafeRelativePath (text))
                    path = baseDir.getChildFile (text.replaceCharacter ('\\', '/')).getFullPathName().toStdString();
            });
        return r;
    }

    juce::File nextVersionFile (const juce::File& song)
    {
        auto stem = song.getFileNameWithoutExtension();
        const auto ext = song.getFileExtension().isNotEmpty() ? song.getFileExtension() : juce::String (songFileExtension);
        int number = 1;
        // A trailing "_N" is the version number of a file saved this way before.
        const auto underscore = stem.lastIndexOfChar ('_');
        if (underscore > 0 && underscore < stem.length() - 1 && stem.substring (underscore + 1).containsOnly ("0123456789")
            && stem.length() - underscore - 1 <= 6)
        {
            number = stem.substring (underscore + 1).getIntValue();
            stem = stem.substring (0, underscore);
        }
        const auto folder = song.getParentDirectory();
        for (int n = std::max (2, number + 1); n < number + 10000; ++n)
        {
            const auto candidate = folder.getChildFile (stem + "_" + juce::String (n) + ext);
            if (! candidate.exists())
                return candidate;
        }
        return folder.getNonexistentChildFile (stem + "_v", ext, false);
    }

    core::Result saveChannelState (const model::MixerChannel& channel, const juce::File& file)
    {
        auto root = obj();
        set (root, "format", "music-studio-channel");
        set (root, "version", channelStateVersion);
        set (root, "channel", channelToVar (channel, false));
        juce::TemporaryFile temp (file);
        if (! temp.getFile().replaceWithText (juce::JSON::toString (root), false, false, "\n") || ! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Could not write " + file.getFullPathName().toStdString());
        return core::Result::success();
    }

    core::Result loadChannelState (const juce::File& file, model::MixerChannel& out)
    {
        if (! file.existsAsFile())
            return core::Result::failure ("File not found: " + file.getFullPathName().toStdString());
        if (file.getSize() > 256 * 1024 * 1024)
            return core::Result::failure (file.getFileName().toStdString() + " is too large to be a channel state.");
        const auto root = juce::JSON::parse (file.loadFileAsString());
        if (! root.isObject() || root["format"].toString() != "music-studio-channel" || ! root["channel"].isObject())
            return core::Result::failure (file.getFileName().toStdString() + " is not a Music Studio channel state.");
        out = channelFromVar (root["channel"], false);
        return core::Result::success();
    }
}
