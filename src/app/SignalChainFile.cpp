#include "SignalChainFile.h"

#include "ChainData.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/model/Roles.h>

#include <algorithm>
#include <cmath>
#include <set>

namespace ms::app::signalChains
{
    namespace
    {
        constexpr const char* fileName = "signal_chains.json";

        juce::String str (const juce::var& v) { return v.isString() ? v.toString() : juce::String(); }

        float number (const juce::var& v, float fallback)
        {
            if (v.isInt() || v.isInt64() || v.isDouble())
                return static_cast<float> (static_cast<double> (v));
            return fallback;
        }

        using Fields = std::initializer_list<const char*>;
        constexpr Fields stepFields { "effect", "label", "plugin", "bypassed", "preset", "pluginState", "params", "key" };
        constexpr Fields sendFields { "bus", "return", "throw", "levelDb", "preFader" };
        constexpr Fields busFields { "id", "name", "inserts", "parent" };
        constexpr Fields returnFields { "id", "name", "inserts", "parent", "feedsInto", "feedsIntoDb", "variants" };
        constexpr Fields variantFields { "id", "name", "notes", "changes", "choices" };
        constexpr Fields chainFields { "id", "name", "role", "bus", "pan", "mono", "trimTargetDb", "inserts", "sends", "variants" };
        constexpr Fields rootFields { "about", "version", "revision", "buses", "returns", "chains" };

        bool isKnown (Fields known, const std::string& key) noexcept
        {
            return std::any_of (known.begin(), known.end(), [&key] (const char* k) { return key == k; });
        }

        /** Keeps what this build does not know, so saving never loses it. */
        void loadUnknown (const juce::var& v, Fields known, std::map<std::string, std::string>& out)
        {
            auto* dyn = v.getDynamicObject();
            if (dyn == nullptr)
                return;
            constexpr int maxUnknownKeys = 64;
            constexpr size_t maxFieldBytes = 1024u * 1024u;
            int kept = 0;
            for (const auto& prop : dyn->getProperties())
            {
                const auto key = prop.name.toString().toStdString();
                if (key.empty() || isKnown (known, key))
                    continue;
                if (++kept > maxUnknownKeys)
                    break;
                auto* wrapper = new juce::DynamicObject();
                wrapper->setProperty ("v", prop.value);
                const auto encoded = juce::JSON::toString (juce::var (wrapper), true).toStdString();
                if (encoded.size() <= maxFieldBytes)
                    out[key] = encoded;
            }
        }

        void writeUnknown (juce::DynamicObject* o, Fields known, const std::map<std::string, std::string>& fields)
        {
            if (o == nullptr)
                return;
            for (const auto& [key, encoded] : fields)
            {
                if (key.empty() || isKnown (known, key))
                    continue;
                juce::var wrapper;
                if (juce::JSON::parse (juce::String::fromUTF8 (encoded.c_str()), wrapper).wasOk()
                    && wrapper.isObject() && wrapper.hasProperty ("v"))
                {
                    o->setProperty (juce::Identifier (key), wrapper["v"]);
                }
            }
        }

        /** One insert; empty string on success, otherwise what is wrong. */
        juce::String readStep (const juce::var& v, model::chains::Step& step, juce::String* nonFatalNotice = nullptr)
        {
            if (! v.isObject())
                return "an insert is not an object";
            step.effect = str (v["effect"]).toStdString();
            step.label = str (v["label"]).toStdString();
            step.plugin = str (v["plugin"]).toStdString();
            step.bypassed = static_cast<bool> (v["bypassed"]);
            if (dsp::isRetiredNativeEffectId (step.effect))
            {
                step.preset = str (v["preset"]).toStdString();
                if (v.hasProperty ("pluginState") && v["pluginState"].isString())
                {
                    auto state = str (v["pluginState"]).toStdString();
                    constexpr size_t maxChars = 64u * 1024 * 1024;
                    if (state.size() <= maxChars)
                        step.pluginState = std::move (state);
                }
                if (auto* params = v["params"].getDynamicObject())
                {
                    constexpr int maxParamKeys = 1024;
                    constexpr double maxMagnitude = 1.0e30;
                    int seen = 0;
                    for (const auto& p : params->getProperties())
                    {
                        if (++seen > maxParamKeys)
                            break;
                        if (! (p.value.isInt() || p.value.isInt64() || p.value.isDouble()))
                            continue;
                        const double d = static_cast<double> (p.value);
                        if (! std::isfinite (d) || std::abs (d) > maxMagnitude)
                            continue;
                        step.params[p.name.toString().toStdString()] = static_cast<float> (d);
                    }
                }
                loadUnknown (v, stepFields, step.unknownFieldsJson);
                if (nonFatalNotice != nullptr)
                {
                    const auto* label = dsp::retiredNativeEffectLabel (step.effect);
                    *nonFatalNotice = juce::String (label != nullptr ? label : "Legacy built-in effect")
                                    + " preserved as inactive placeholder";
                }
                return {};
            }
            const auto type = dsp::effectTypeFromString (step.effect);
            if (! type)
                return "unknown effect \"" + juce::String (step.effect) + "\"";
            step.keyRole = str (v["key"]).toStdString();
            if (! step.keyRole.empty() && ! model::roles::fromId (step.keyRole))
                return juce::String (step.effect) + " is keyed by an unknown role \"" + juce::String (step.keyRole) + "\"";
            loadUnknown (v, stepFields, step.unknownFieldsJson);
            // "preset": a built-in preset of this effect (ADR-0103) fills every setting; "params" may then change some.
            if (const auto presetId = str (v["preset"]).toStdString(); ! presetId.empty())
            {
                dsp::EffectType presetType {};
                const auto* preset = dsp::findBuiltInPreset (presetId, &presetType);
                if (preset == nullptr || presetType != *type)
                    return juce::String (step.effect) + " has no preset \"" + juce::String (presetId) + "\"";
                const auto values = dsp::valuesFor (*type, *preset);
                const auto& specs = dsp::paramSpecs (*type);
                for (size_t i = 0; i < specs.size(); ++i)
                    step.params[specs[i].id] = values[i];
                if (step.label.empty())
                    step.label = preset->name;
            }
            if (auto* params = v["params"].getDynamicObject())
                for (const auto& p : params->getProperties())
                {
                    const auto id = p.name.toString().toStdString();
                    const auto index = dsp::paramIndex (*type, id);
                    if (index < 0)
                        return juce::String (step.effect) + " has no setting \"" + juce::String (id) + "\"";
                    const auto& spec = dsp::paramSpecs (*type)[static_cast<size_t> (index)];
                    const auto value = number (p.value, spec.defaultValue);
                    if (! std::isfinite (value) || value < spec.min || value > spec.max)
                        return juce::String (step.effect) + " " + juce::String (id) + " " + juce::String (value) + " is outside "
                             + juce::String (spec.min) + " to " + juce::String (spec.max);
                    step.params[id] = value;
                }
            return {};
        }

        /** Where a factory record comes from ("Inserts row 45"), for messages. */
        juce::String sourceOf (const juce::var& v)
        {
            const auto source = str (v["source"]);
            return source.isEmpty() ? juce::String() : ", " + source;
        }

        void readSteps (const juce::var& list, std::vector<model::chains::Step>& out, const juce::String& where, juce::StringArray& problems)
        {
            int slot = 0;
            if (auto* arr = list.getArray())
                for (const auto& v : *arr)
                {
                    ++slot;
                    if (static_cast<int> (out.size()) >= model::MixerChannel::maxEffects)
                    {
                        problems.add (where + ": more than " + juce::String (model::MixerChannel::maxEffects) + " inserts, the rest left out");
                        break;
                    }
                    model::chains::Step step;
                    juce::String notice;
                    if (const auto error = readStep (v, step, &notice); error.isNotEmpty())
                        problems.add (where + ": " + error + ", insert left out (slot " + juce::String (slot) + sourceOf (v) + ")");
                    else
                    {
                        if (notice.isNotEmpty())
                            problems.add (where + ": " + notice);
                        out.push_back (std::move (step));
                    }
                }
        }

        /** One change of a variant, checked against the chain it will change; what is wrong, or empty. */
        juce::String readChange (const juce::var& v, const model::chains::Chain& chain, const model::chains::ChainSet& set,
                                 model::chains::VariantChange& out)
        {
            using K = model::chains::VariantChange::Kind;
            if (! v.isObject())
                return "a change is not an object";
            const auto whole = [&v] (const char* key) { return v[key].isInt() ? static_cast<int> (v[key]) : 0; };
            const auto oneStep = [&]() -> juce::String
            {
                out.steps.emplace_back();
                return readStep (v["effect"], out.steps.back());
            };
            if (v.hasProperty ("insertAt"))
            {
                out.kind = K::insertSlot;
                out.slot = whole ("insertAt");
                return oneStep();
            }
            if (v.hasProperty ("move"))
            {
                out.kind = K::moveSlot;
                out.slot = whole ("move");
                out.to = whole ("to");
                return {};
            }
            if (v.hasProperty ("slot"))
            {
                out.slot = whole ("slot");
                if (v.hasProperty ("effect"))
                {
                    out.kind = K::replaceSlot;
                    return oneStep();
                }
                out.kind = K::editSlot;
                if (v["on"].isBool())
                    out.on = static_cast<bool> (v["on"]);
                if (out.slot < 1 || out.slot > static_cast<int> (chain.inserts.size()))
                    return "there is no slot " + juce::String (out.slot);
                if (v.hasProperty ("params"))
                {
                    // Read as a step of the effect in that slot, so ids and ranges get the same checks.
                    auto* o = new juce::DynamicObject();
                    const juce::var asStep (o);
                    o->setProperty ("effect", juce::String (chain.inserts[static_cast<size_t> (out.slot - 1)].effect));
                    o->setProperty ("params", v["params"]);
                    model::chains::Step step;
                    if (const auto error = readStep (asStep, step); error.isNotEmpty())
                        return error;
                    out.params = std::move (step.params);
                }
                return {};
            }
            if (auto* steps = v["chain"].getArray())
            {
                out.kind = K::replaceChain;
                for (const auto& s : *steps)
                {
                    out.steps.emplace_back();
                    if (const auto error = readStep (s, out.steps.back()); error.isNotEmpty())
                        return error;
                }
                return {};
            }
            if (v.hasProperty ("return"))
            {
                out.kind = K::setSend;
                out.returnId = str (v["return"]).toStdString();
                if (set.returnSpec (out.returnId) == nullptr)
                    return "no return \"" + juce::String (out.returnId) + "\"";
                out.silent = static_cast<bool> (v["silent"]);
                out.levelDb = juce::jlimit (-60.0f, model::Send::maxLevelDb, number (v["levelDb"], -18.0f));
                return {};
            }
            if (static_cast<bool> (v["silenceSends"])) { out.kind = K::silenceSends; return {}; }
            if (v.hasProperty ("pan"))
            {
                out.kind = K::setPan;
                out.pan = juce::jlimit (-1.0f, 1.0f, number (v["pan"], 0.0f));
                return {};
            }
            if (v.hasProperty ("mono"))
            {
                out.kind = K::setMono;
                out.mono = static_cast<bool> (v["mono"]);
                return {};
            }
            return "a change this version does not know";
        }

        /** Reads a list of variants. One that does not fit its chain is left out whole: half a
            variant would sound like neither version. */
        void readVariants (const juce::var& list, const model::chains::Chain& base, const model::chains::ChainSet& set,
                           std::vector<model::chains::Variant>& out, const juce::String& where, juce::StringArray& problems,
                           bool insertsOnly = false, bool choices = false)
        {
            if (auto* arr = list.getArray())
                for (const auto& v : *arr)
                {
                    model::chains::Variant variant;
                    variant.id = str (v["id"]).toStdString();
                    variant.name = str (v["name"]).toStdString();
                    variant.notes = str (v["notes"]).toStdString();
                    const auto label = where + (choices ? ", choice \"" : ", variant \"") + juce::String::fromUTF8 (variant.id.c_str()) + "\"" + sourceOf (v);
                    if (variant.id.empty() || std::any_of (out.begin(), out.end(), [&] (const auto& o) { return o.id == variant.id; }))
                    {
                        problems.add (label + ": needs an id of its own, left out");
                        continue;
                    }
                    auto chain = base;
                    bool good = true;
                    int n = 0;
                    if (auto* changes = v["changes"].getArray())
                        for (const auto& c : *changes)
                        {
                            ++n;
                            model::chains::VariantChange change;
                            auto error = readChange (c, chain, set, change);
                            using K = model::chains::VariantChange::Kind;
                            if (insertsOnly && error.isEmpty()
                                && (change.kind == K::setSend || change.kind == K::silenceSends || change.kind == K::setPan || change.kind == K::setMono))
                                error = "a return's variant can only change its effects";
                            if (std::string why; error.isEmpty() && ! model::chains::applyChange (chain, change, why))
                                error = why.empty() ? juce::String ("it does not fit the chain") : juce::String (why);
                            if (error.isNotEmpty())
                            {
                                problems.add (label + ", change " + juce::String (n) + ": " + error + ", variant left out");
                                good = false;
                                break;
                            }
                            variant.changes.push_back (std::move (change));
                        }
                    if (! good)
                        continue;
                    if (! choices)
                        readVariants (v["choices"], chain, set, variant.choices, label, problems, insertsOnly, true);
                    loadUnknown (v, variantFields, variant.unknownFieldsJson);
                    out.push_back (std::move (variant));
                }
        }

        int versionOf (const juce::var& root) { return root.isObject() && root.hasProperty ("version") ? static_cast<int> (root["version"]) : 1; }

        juce::String tooNew (int version)
        {
            return "The signal chains file is version " + juce::String (version) + ", made by a newer Music Studio. It was left as it is.";
        }
    }

    juce::StringArray parse (const juce::String& json, model::chains::ChainSet& out)
    {
        juce::StringArray problems;
        out = {};
        juce::var root;
        if (const auto result = juce::JSON::parse (json, root); result.failed() || ! root.isObject())
        {
            problems.add ("The file is not valid JSON" + (result.failed() ? ": " + result.getErrorMessage() : juce::String()));
            return problems;
        }

        if (const auto version = versionOf (root); version > newestVersion)
        {
            problems.add (tooNew (version));
            return problems;
        }
        out.revision = static_cast<int> (juce::jlimit (0.0f, 1.0e6f, number (root["revision"], 0.0f)));
        loadUnknown (root, rootFields, out.unknownFieldsJson);

        // Every Space reverb and Echo delay preset can be a return bus (ADR-0103); sends name them by id.
        for (auto type : { dsp::EffectType::spaceReverb, dsp::EffectType::echoDelay })
            for (const auto& preset : dsp::builtInPresets (type))
            {
                model::chains::ReturnSpec ret;
                ret.id = preset.id;
                ret.name = preset.name;
                auto& insert = ret.inserts.emplace_back();
                insert.effect = dsp::toString (type);
                insert.label = preset.name;
                const auto values = dsp::valuesFor (type, preset);
                const auto& specs = dsp::paramSpecs (type);
                for (size_t i = 0; i < specs.size(); ++i)
                    insert.params[specs[i].id] = values[i];
                ret.feedsInto = preset.feedsInto;
                ret.feedsIntoDb = preset.feedsIntoDb;
                out.returns.push_back (std::move (ret));
            }

        if (auto* buses = root["buses"].getArray())
            for (const auto& b : *buses)
            {
                model::chains::BusSpec bus;
                bus.id = str (b["id"]).toStdString();
                bus.name = str (b["name"]).trim().toStdString();
                if (bus.id.empty() || bus.name.empty())
                {
                    problems.add ("A bus without an id or name was left out");
                    continue;
                }
                if (out.bus (bus.id) != nullptr)
                {
                    problems.add ("A second bus \"" + juce::String (bus.id) + "\" was left out" + sourceOf (b));
                    continue;
                }
                bus.parent = str (b["parent"]).toStdString();
                readSteps (b["inserts"], bus.inserts, juce::String (bus.name), problems);
                loadUnknown (b, busFields, bus.unknownFieldsJson);
                out.buses.push_back (std::move (bus));
            }
        // A group feeds a group that exists, and following the parents always ends at the master.
        for (auto& bus : out.buses)
        {
            if (! bus.parent.empty() && out.bus (bus.parent) == nullptr)
            {
                problems.add (juce::String::fromUTF8 (bus.name.c_str()) + ": no bus \"" + juce::String (bus.parent) + "\" to feed, it goes to the master");
                bus.parent.clear();
            }
            size_t steps = 0;
            for (const auto* b = &bus; b != nullptr && ! b->parent.empty(); b = out.bus (b->parent))
                if (++steps > out.buses.size())
                {
                    problems.add (juce::String::fromUTF8 (bus.name.c_str()) + ": its parents go round in a circle, it goes to the master");
                    bus.parent.clear();
                    break;
                }
        }

        if (auto* returns = root["returns"].getArray())
        {
            for (const auto& r : *returns)
            {
                model::chains::ReturnSpec ret;
                ret.id = str (r["id"]).toStdString();
                ret.name = str (r["name"]).trim().toStdString();
                if (ret.id.empty() || ret.name.empty())
                {
                    problems.add ("A return without an id or name was left out" + sourceOf (r));
                    continue;
                }
                const auto same = std::find_if (out.returns.begin(), out.returns.end(), [&ret] (const auto& o) { return o.id == ret.id; });
                if (same != out.returns.end() && same->fromFile)
                {
                    problems.add ("A second return \"" + juce::String (ret.id) + "\" was left out" + sourceOf (r));
                    continue;
                }
                ret.fromFile = true;
                ret.feedsInto = str (r["feedsInto"]).toStdString();
                ret.feedsIntoDb = juce::jlimit (-60.0f, model::Send::maxLevelDb, number (r["feedsIntoDb"], -18.0f));
                ret.parent = str (r["parent"]).toStdString();
                if (! ret.parent.empty() && out.bus (ret.parent) == nullptr)
                {
                    problems.add (juce::String::fromUTF8 (ret.name.c_str()) + ": no bus \"" + juce::String (ret.parent) + "\" to feed, it goes to the master");
                    ret.parent.clear();
                }
                readSteps (r["inserts"], ret.inserts, juce::String::fromUTF8 (ret.name.c_str()), problems);
                model::chains::Chain effects;
                effects.inserts = ret.inserts;
                readVariants (r["variants"], effects, out, ret.variants, juce::String::fromUTF8 (ret.name.c_str()), problems, true);
                loadUnknown (r, returnFields, ret.unknownFieldsJson);
                if (same != out.returns.end())
                    *same = std::move (ret);   // the file's own version of a built-in return
                else
                    out.returns.push_back (std::move (ret));
            }
            for (auto& ret : out.returns)
                if (! ret.feedsInto.empty() && (ret.feedsInto == ret.id || out.returnSpec (ret.feedsInto) == nullptr))
                {
                    problems.add (juce::String::fromUTF8 (ret.name.c_str()) + ": no return \"" + juce::String (ret.feedsInto) + "\" to feed");
                    ret.feedsInto.clear();
                }
            for (auto& ret : out.returns)
            {
                size_t steps = 0;
                for (const auto* at = &ret; at != nullptr && ! at->feedsInto.empty(); at = out.returnSpec (at->feedsInto))
                    if (++steps > out.returns.size())
                    {
                        problems.add (juce::String::fromUTF8 (ret.name.c_str()) + ": its returns feed each other in a circle, so it feeds none");
                        ret.feedsInto.clear();
                        break;
                    }
            }
        }

        if (auto* chains = root["chains"].getArray())
            for (const auto& c : *chains)
            {
                model::chains::Chain chain;
                chain.role = str (c["role"]).toStdString();
                if (! model::roles::fromId (chain.role))
                {
                    problems.add ("Unknown role \"" + juce::String (chain.role) + "\", chain left out");
                    continue;
                }
                if (out.chainFor (chain.role) != nullptr)
                {
                    problems.add ("A second chain for " + juce::String (chain.role) + " was left out");
                    continue;
                }
                chain.bus = str (c["bus"]).toStdString();
                if (! chain.bus.empty() && chain.bus != model::chains::instrumentsBus && out.bus (chain.bus) == nullptr)
                {
                    problems.add (juce::String (chain.role) + ": no bus \"" + juce::String (chain.bus) + "\", it stays on the master");
                    chain.bus.clear();
                }
                chain.pan = juce::jlimit (-1.0f, 1.0f, number (c["pan"], 0.0f));
                chain.mono = static_cast<bool> (c["mono"]);
                chain.trimTargetDb = juce::jlimit (-40.0f, 0.0f, number (c["trimTargetDb"], -18.0f));
                readSteps (c["inserts"], chain.inserts, juce::String (chain.role), problems);
                if (auto* sends = c["sends"].getArray())
                    for (const auto& s : *sends)
                    {
                        model::chains::ChainSend send;
                        send.bus = str (s["bus"]).trim().toStdString();
                        send.returnId = str (s["return"]).trim().toStdString();
                        send.isThrow = static_cast<bool> (s["throw"]);
                        const auto* ret = out.returnSpec (send.returnId);
                        float fallbackDb = -18.0f;
                        if (! send.returnId.empty())
                        {
                            if (ret == nullptr)
                            {
                                problems.add (juce::String (chain.role) + ": no return \"" + juce::String (send.returnId) + "\", send left out");
                                continue;
                            }
                            if (const auto* preset = dsp::findBuiltInPreset (send.returnId); preset != nullptr && preset->sendDb)
                                fallbackDb = *preset->sendDb;
                            else if (! s.hasProperty ("levelDb"))
                                send.isThrow = true;   // the preset is a throw: no send level of its own
                        }
                        send.levelDb = juce::jlimit (-60.0f, model::Send::maxLevelDb, number (s["levelDb"], fallbackDb));
                        send.preFader = static_cast<bool> (s["preFader"]);
                        loadUnknown (s, sendFields, send.unknownFieldsJson);
                        if (send.bus.empty() && send.returnId.empty())
                            problems.add (juce::String (chain.role) + ": a send without a bus was left out");
                        else
                            chain.sends.push_back (std::move (send));
                    }
                chain.id = str (c["id"]).toStdString();
                chain.name = str (c["name"]).toStdString();
                if (! chain.id.empty() && std::any_of (out.chains.begin(), out.chains.end(), [&chain] (const auto& o) { return o.id == chain.id; }))
                {
                    problems.add ("A second chain with the id \"" + juce::String (chain.id) + "\" was left out" + sourceOf (c));
                    continue;
                }
                loadUnknown (c, chainFields, chain.unknownFieldsJson);
                readVariants (c["variants"], chain, out, chain.variants, juce::String (chain.role), problems);
                out.chains.push_back (std::move (chain));
            }
        return problems;
    }

    namespace
    {
        juce::var stepsJson (const std::vector<model::chains::Step>& steps)
        {
            juce::Array<juce::var> list;
            for (const auto& step : steps)
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("effect", juce::String::fromUTF8 (step.effect.c_str()));
                if (! step.label.empty())
                    o->setProperty ("label", juce::String::fromUTF8 (step.label.c_str()));
                if (! step.plugin.empty())
                    o->setProperty ("plugin", juce::String::fromUTF8 (step.plugin.c_str()));
                if (! step.preset.empty())
                    o->setProperty ("preset", juce::String::fromUTF8 (step.preset.c_str()));
                if (! step.pluginState.empty())
                    o->setProperty ("pluginState", juce::String::fromUTF8 (step.pluginState.c_str()));
                if (step.bypassed)
                    o->setProperty ("bypassed", true);
                if (! step.keyRole.empty())
                    o->setProperty ("key", juce::String (step.keyRole));
                auto* params = new juce::DynamicObject();
                // In the effect's own parameter order, so the file reads like the editor.
                if (const auto type = dsp::effectTypeFromString (step.effect))
                {
                    for (const auto& spec : dsp::paramSpecs (*type))
                        if (const auto it = step.params.find (spec.id); it != step.params.end())
                            params->setProperty (spec.id, std::round (static_cast<double> (it->second) * 1000.0) / 1000.0);
                }
                else if (dsp::isRetiredNativeEffectId (step.effect))
                {
                    for (const auto& [id, val] : step.params)
                        params->setProperty (juce::Identifier (id), std::round (static_cast<double> (val) * 1000.0) / 1000.0);
                }
                o->setProperty ("params", juce::var (params));
                writeUnknown (o, stepFields, step.unknownFieldsJson);
                list.add (juce::var (o));
            }
            return list;
        }
    }

    namespace
    {
        juce::String text (const std::string& t) { return juce::String::fromUTF8 (t.c_str()); }
        double rounded (float v, double steps) { return std::round (static_cast<double> (v) * steps) / steps; }

        void setText (juce::DynamicObject* o, const char* key, const std::string& value)
        {
            if (! value.empty())
                o->setProperty (key, text (value));
        }

        juce::var changeJson (const model::chains::VariantChange& c)
        {
            using K = model::chains::VariantChange::Kind;
            auto* o = new juce::DynamicObject();
            const juce::var out (o);
            const auto step = [&c] { return stepsJson (c.steps)[0]; };
            switch (c.kind)
            {
                case K::editSlot:
                    o->setProperty ("slot", c.slot);
                    if (c.on)
                        o->setProperty ("on", *c.on);
                    if (! c.params.empty())
                    {
                        auto* params = new juce::DynamicObject();
                        for (const auto& [id, value] : c.params)
                            params->setProperty (juce::Identifier (id), rounded (value, 1000.0));
                        o->setProperty ("params", juce::var (params));
                    }
                    break;
                case K::replaceSlot:  o->setProperty ("slot", c.slot);     o->setProperty ("effect", step()); break;
                case K::insertSlot:   o->setProperty ("insertAt", c.slot); o->setProperty ("effect", step()); break;
                case K::moveSlot:     o->setProperty ("move", c.slot);     o->setProperty ("to", c.to); break;
                case K::replaceChain: o->setProperty ("chain", stepsJson (c.steps)); break;
                case K::setSend:
                    o->setProperty ("return", text (c.returnId));
                    if (c.silent) o->setProperty ("silent", true);
                    else          o->setProperty ("levelDb", rounded (c.levelDb, 10.0));
                    break;
                case K::silenceSends: o->setProperty ("silenceSends", true); break;
                case K::setPan:       o->setProperty ("pan", rounded (c.pan, 1000.0)); break;
                case K::setMono:      o->setProperty ("mono", c.mono); break;
            }
            return out;
        }

        juce::var variantsJson (const std::vector<model::chains::Variant>& variants)
        {
            juce::Array<juce::var> list;
            for (const auto& v : variants)
            {
                auto* o = new juce::DynamicObject();
                setText (o, "id", v.id);
                setText (o, "name", v.name);
                setText (o, "notes", v.notes);
                juce::Array<juce::var> changes;
                for (const auto& c : v.changes)
                    changes.add (changeJson (c));
                o->setProperty ("changes", changes);
                if (! v.choices.empty())
                    o->setProperty ("choices", variantsJson (v.choices));
                writeUnknown (o, variantFields, v.unknownFieldsJson);
                list.add (juce::var (o));
            }
            return list;
        }

        juce::var busJson (const model::chains::BusSpec& b)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", text (b.id));
            o->setProperty ("name", text (b.name));
            setText (o, "parent", b.parent);
            o->setProperty ("inserts", stepsJson (b.inserts));
            writeUnknown (o, busFields, b.unknownFieldsJson);
            return juce::var (o);
        }

        juce::var returnJson (const model::chains::ReturnSpec& r)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", text (r.id));
            o->setProperty ("name", text (r.name));
            setText (o, "parent", r.parent);
            if (! r.feedsInto.empty())
            {
                o->setProperty ("feedsInto", text (r.feedsInto));
                o->setProperty ("feedsIntoDb", rounded (r.feedsIntoDb, 10.0));
            }
            o->setProperty ("inserts", stepsJson (r.inserts));
            if (! r.variants.empty())
                o->setProperty ("variants", variantsJson (r.variants));
            writeUnknown (o, returnFields, r.unknownFieldsJson);
            return juce::var (o);
        }

        juce::var chainJson (const model::chains::Chain& c)
        {
            auto* o = new juce::DynamicObject();
            setText (o, "id", c.id);
            setText (o, "name", c.name);
            o->setProperty ("role", text (c.role));
            setText (o, "bus", c.bus);
            if (std::abs (c.pan) > 0.0001f)
                o->setProperty ("pan", rounded (c.pan, 1000.0));
            if (c.mono)
                o->setProperty ("mono", true);
            o->setProperty ("trimTargetDb", rounded (c.trimTargetDb, 10.0));
            o->setProperty ("inserts", stepsJson (c.inserts));
            juce::Array<juce::var> sends;
            for (const auto& snd : c.sends)
            {
                auto* so = new juce::DynamicObject();
                setText (so, "bus", snd.bus);
                setText (so, "return", snd.returnId);   // ADR-0103
                if (snd.isThrow)
                    so->setProperty ("throw", true);
                so->setProperty ("levelDb", rounded (snd.levelDb, 10.0));
                if (snd.preFader)
                    so->setProperty ("preFader", true);
                writeUnknown (so, sendFields, snd.unknownFieldsJson);
                sends.add (juce::var (so));
            }
            if (! sends.isEmpty())
                o->setProperty ("sends", sends);
            if (! c.variants.empty())
                o->setProperty ("variants", variantsJson (c.variants));
            writeUnknown (o, chainFields, c.unknownFieldsJson);
            return juce::var (o);
        }

        /** True when the set holds something a version 1 reader would lose. */
        bool needsVersion2 (const model::chains::ChainSet& set)
        {
            const auto keyed = [] (const std::vector<model::chains::Step>& steps)
            {
                return std::any_of (steps.begin(), steps.end(), [] (const auto& s) { return ! s.keyRole.empty(); });
            };
            return set.revision > 0
                || std::any_of (set.returns.begin(), set.returns.end(), [] (const auto& r) { return r.fromFile; })
                || std::any_of (set.buses.begin(), set.buses.end(), [&] (const auto& b) { return ! b.parent.empty() || keyed (b.inserts); })
                || std::any_of (set.chains.begin(), set.chains.end(), [&] (const auto& c)
                                { return ! c.id.empty() || ! c.name.empty() || ! c.variants.empty() || keyed (c.inserts); });
        }
    }

    juce::String toJson (const model::chains::ChainSet& set)
    {
        auto* root = new juce::DynamicObject();
        const juce::var out (root);
        juce::var builtInRoot;
        if (juce::JSON::parse (builtInText(), builtInRoot).wasOk())
            root->setProperty ("about", builtInRoot["about"]);
        root->setProperty ("version", needsVersion2 (set) ? 2 : 1);
        if (set.revision > 0)
            root->setProperty ("revision", set.revision);
        juce::Array<juce::var> buses, returns, chains;
        for (const auto& b : set.buses)
            buses.add (busJson (b));
        root->setProperty ("buses", buses);
        for (const auto& r : set.returns)
            if (r.fromFile)
                returns.add (returnJson (r));
        if (! returns.isEmpty())
            root->setProperty ("returns", returns);
        for (const auto& c : set.chains)
            chains.add (chainJson (c));
        root->setProperty ("chains", chains);
        writeUnknown (root, rootFields, set.unknownFieldsJson);
        return juce::JSON::toString (out);
    }

    juce::Result saveUserFile (const juce::File& folder, const model::chains::ChainSet& set)
    {
        if (! folder.createDirectory())
            return juce::Result::fail ("Cannot make the folder " + folder.getFullPathName());
        const auto file = userFile (folder);
        // A newer file was not loaded, so writing here would replace chains nobody has seen.
        if (juce::var root; file.existsAsFile() && juce::JSON::parse (file.loadFileAsString(), root).wasOk() && versionOf (root) > newestVersion)
            return juce::Result::fail (tooNew (versionOf (root)));
        if (! file.replaceWithText (toJson (set)))
            return juce::Result::fail ("Cannot write " + file.getFullPathName());
        return juce::Result::ok();
    }

    juce::String builtInText()
    {
        return juce::String::fromUTF8 (ChainData::signal_chains_json, ChainData::signal_chains_jsonSize);
    }

    const model::chains::ChainSet& builtIn()
    {
        static const model::chains::ChainSet set = []
        {
            model::chains::ChainSet s;
            (void) parse (builtInText(), s);
            return s;
        }();
        return set;
    }

    juce::String factoryText()
    {
        return juce::String::fromUTF8 (ChainData::factory_chains_json, ChainData::factory_chains_jsonSize);
    }

    const model::chains::ChainSet& factory()
    {
        static const model::chains::ChainSet set = []
        {
            model::chains::ChainSet s;
            (void) parse (factoryText(), s);
            return s;
        }();
        return set;
    }

    model::chains::EffectFacts effectFacts()
    {
        model::chains::EffectFacts facts;
        facts.name = [] (const std::string& effect)
        {
            const auto type = dsp::effectTypeFromString (effect);
            return type ? std::string (dsp::displayName (*type)) : std::string();
        };
        facts.defaultValue = [] (const std::string& effect, const std::string& param) -> std::optional<float>
        {
            const auto type = dsp::effectTypeFromString (effect);
            const auto index = type ? dsp::paramIndex (*type, param) : -1;
            return index < 0 ? std::nullopt : std::optional<float> (dsp::paramSpecs (*type)[static_cast<size_t> (index)].defaultValue);
        };
        return facts;
    }

    juce::File userFile (const juce::File& folder) { return folder.getChildFile (fileName); }

    juce::Result saveUserChain (const juce::File& folder, const model::chains::Chain& edited, const model::chains::ChainSet& from)
    {
        model::chains::ChainSet own;
        if (const auto file = userFile (folder); file.existsAsFile())
        {
            // Anything the reader leaves out would be lost by writing the file back.
            if (const auto problems = parse (file.loadFileAsString(), own); ! problems.isEmpty())
                return juce::Result::fail ("Your signal chains file has a problem, so it was not changed. First: " + problems[0]);
        }
        else
            own = builtIn();

        auto chain = edited;
        chain.id.clear();
        chain.variants.clear();
        // Lists grow while they are walked, so by index. The reader has refused circles.
        std::vector<std::string> groups, returns;
        if (chain.bus == model::chains::instrumentsBus)
        {
            for (const auto& b : from.buses)
                if (b.id.rfind (model::chains::instrumentsBus, 0) == 0)
                    groups.push_back (b.id);
        }
        else if (! chain.bus.empty())
            groups.push_back (chain.bus);
        for (const auto& s : chain.sends)
            if (! s.returnId.empty())
                returns.push_back (s.returnId);
        for (size_t i = 0; i < returns.size(); ++i)
            if (own.returnSpec (returns[i]) == nullptr)
                if (const auto* r = from.returnSpec (returns[i]))
                {
                    own.returns.push_back (*r);
                    if (! r->feedsInto.empty()) returns.push_back (r->feedsInto);
                    if (! r->parent.empty())    groups.push_back (r->parent);
                }
        for (size_t i = 0; i < groups.size(); ++i)
            if (own.bus (groups[i]) == nullptr)
                if (const auto* b = from.bus (groups[i]))
                {
                    own.buses.push_back (*b);
                    if (! b->parent.empty()) groups.push_back (b->parent);
                }
        const auto same = std::find_if (own.chains.begin(), own.chains.end(), [&chain] (const auto& c) { return c.role == chain.role; });
        if (same != own.chains.end()) *same = std::move (chain);
        else                          own.chains.push_back (std::move (chain));
        return saveUserFile (folder, own);
    }

    juce::File ensureUserFile (const juce::File& folder)
    {
        const auto file = userFile (folder);
        if (! file.existsAsFile())
        {
            (void) folder.createDirectory();
            (void) file.replaceWithText (builtInText());
        }
        return file;
    }

    model::chains::ChainSet load (const juce::File& folder, juce::StringArray& problems)
    {
        const auto file = userFile (folder);
        if (! file.existsAsFile())
            return builtIn();
        model::chains::ChainSet set;
        problems = parse (file.loadFileAsString(), set);
        if (set.chains.empty() && set.buses.empty())
        {
            problems.add ("Your signal chains file has nothing usable, so the built-in chains are used.");
            return builtIn();
        }
        return set;
    }

    namespace
    {
        /** The settings as text, with every setting written out, so a file saved before an effect
            gained a setting still compares as the same sound. */
        std::vector<model::chains::Step> completed (std::vector<model::chains::Step> steps)
        {
            for (auto& step : steps)
                if (const auto type = dsp::effectTypeFromString (step.effect))
                    for (const auto& spec : dsp::paramSpecs (*type))
                        step.params.emplace (spec.id, spec.defaultValue);
            return steps;
        }

        juce::String fingerprint (model::chains::Chain c)
        {
            c.inserts = completed (std::move (c.inserts));
            return juce::JSON::toString (chainJson (c), true);
        }

        juce::String fingerprint (model::chains::BusSpec b)
        {
            b.inserts = completed (std::move (b.inserts));
            return juce::JSON::toString (busJson (b), true);
        }

        const std::set<juce::String>& shipped()
        {
            static const auto all = []
            {
                std::set<juce::String> out;
                const auto add = [&out] (const model::chains::ChainSet& set)
                {
                    for (const auto& c : set.chains) out.insert (fingerprint (c));
                    for (const auto& b : set.buses)  out.insert (fingerprint (b));
                };
                juce::var root;
                if (juce::JSON::parse (juce::String::fromUTF8 (ChainData::shipped_chains_json, ChainData::shipped_chains_jsonSize), root).wasOk())
                    if (auto* sets = root["sets"].getArray())
                        for (const auto& s : *sets)
                        {
                            model::chains::ChainSet set;
                            (void) parse (juce::JSON::toString (s), set);
                            add (set);
                        }
                add (builtIn());
                add (factory());
                return out;
            }();
            return all;
        }
    }

    bool wasShipped (const model::chains::Chain& c) { return shipped().count (fingerprint (c)) > 0; }
    bool wasShipped (const model::chains::BusSpec& b) { return shipped().count (fingerprint (b)) > 0; }

    Layered layer (const model::chains::ChainSet& factory, const model::chains::ChainSet& personal)
    {
        Layered out { factory, {} };
        auto& set = out.set;
        const auto putBus = [&set] (const model::chains::BusSpec& bus)
        {
            for (auto& b : set.buses)
                if (b.id == bus.id)
                {
                    // An older file cannot say what a group feeds, so the factory's answer stays.
                    const auto parent = bus.parent.empty() ? b.parent : bus.parent;
                    b = bus;
                    b.parent = parent;
                    return;
                }
            set.buses.push_back (bus);
        };
        for (const auto& bus : personal.buses)
            if (! wasShipped (bus))
                putBus (bus);
        for (const auto& ret : personal.returns)
            if (ret.fromFile)
            {
                const auto same = std::find_if (set.returns.begin(), set.returns.end(), [&ret] (const auto& r) { return r.id == ret.id; });
                if (same != set.returns.end()) *same = ret;
                else                           set.returns.push_back (ret);
            }
        for (const auto& chain : personal.chains)
        {
            if (wasShipped (chain))
                continue;
            out.personalRoles.push_back (chain.role);
            const auto same = std::find_if (set.chains.begin(), set.chains.end(), [&chain] (const auto& c) { return c.role == chain.role; });
            if (same != set.chains.end()) *same = chain;
            else                          set.chains.push_back (chain);
            // The buses it names must still be there, even when a newer factory set has none of them.
            for (const auto& bus : personal.buses)
                if ((bus.id == chain.bus || (chain.bus == model::chains::instrumentsBus && bus.id.rfind (model::chains::instrumentsBus, 0) == 0))
                    && set.bus (bus.id) == nullptr)
                    set.buses.push_back (bus);
        }
        // An edited bus can name a parent only the personal file has. The list grows, so by index.
        for (size_t i = 0; i < set.buses.size(); ++i)
        {
            const auto parent = set.buses[i].parent;
            if (parent.empty() || set.bus (parent) != nullptr)
                continue;
            if (const auto* own = personal.bus (parent))
                set.buses.push_back (*own);
            else
                set.buses[i].parent.clear();
        }
        // Factory and personal parents together could still go round.
        for (auto& bus : set.buses)
        {
            size_t steps = 0;
            for (const auto* b = &bus; b != nullptr && ! b->parent.empty(); b = set.bus (b->parent))
                if (++steps > set.buses.size())
                {
                    bus.parent.clear();
                    break;
                }
        }
        return out;
    }

    Layered loadLayered (const juce::File& folder, juce::StringArray& problems)
    {
        const auto file = userFile (folder);
        if (! file.existsAsFile())
            return { factory(), {} };
        model::chains::ChainSet personal;
        problems = parse (file.loadFileAsString(), personal);
        return layer (factory(), personal);
    }
}
