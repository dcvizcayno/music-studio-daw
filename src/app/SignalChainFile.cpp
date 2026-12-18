#include "SignalChainFile.h"

#include "ChainData.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/model/Roles.h>

#include <cmath>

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

        bool isKnownStepField (const std::string& key) noexcept
        {
            return key == "effect" || key == "label" || key == "plugin" || key == "bypassed"
                || key == "preset" || key == "pluginState" || key == "params";
        }

        void loadUnknownStepFields (const juce::var& v, std::map<std::string, std::string>& out)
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
                if (key.empty() || isKnownStepField (key))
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

        void writeUnknownStepFields (juce::DynamicObject* o, const std::map<std::string, std::string>& fields)
        {
            if (o == nullptr)
                return;
            for (const auto& [key, encoded] : fields)
            {
                if (key.empty() || isKnownStepField (key))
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
                loadUnknownStepFields (v, step.unknownFieldsJson);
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

        void readSteps (const juce::var& list, std::vector<model::chains::Step>& out, const juce::String& where, juce::StringArray& problems)
        {
            if (auto* arr = list.getArray())
                for (const auto& v : *arr)
                {
                    if (static_cast<int> (out.size()) >= model::MixerChannel::maxEffects)
                    {
                        problems.add (where + ": more than " + juce::String (model::MixerChannel::maxEffects) + " inserts, the rest left out");
                        break;
                    }
                    model::chains::Step step;
                    juce::String notice;
                    if (const auto error = readStep (v, step, &notice); error.isNotEmpty())
                        problems.add (where + ": " + error + ", insert left out");
                    else
                    {
                        if (notice.isNotEmpty())
                            problems.add (where + ": " + notice);
                        out.push_back (std::move (step));
                    }
                }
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

        // Every Space reverb and Echo delay preset can be a return bus (ADR-0103); sends name them by id.
        for (auto type : { dsp::EffectType::spaceReverb, dsp::EffectType::echoDelay })
            for (const auto& preset : dsp::builtInPresets (type))
            {
                model::chains::ReturnSpec ret;
                ret.id = preset.id;
                ret.name = preset.name;
                ret.insert.effect = dsp::toString (type);
                ret.insert.label = preset.name;
                const auto values = dsp::valuesFor (type, preset);
                const auto& specs = dsp::paramSpecs (type);
                for (size_t i = 0; i < specs.size(); ++i)
                    ret.insert.params[specs[i].id] = values[i];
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
                readSteps (b["inserts"], bus.inserts, juce::String (bus.name), problems);
                out.buses.push_back (std::move (bus));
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
                        if (send.bus.empty() && send.returnId.empty())
                            problems.add (juce::String (chain.role) + ": a send without a bus was left out");
                        else
                            chain.sends.push_back (std::move (send));
                    }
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
                writeUnknownStepFields (o, step.unknownFieldsJson);
                list.add (juce::var (o));
            }
            return list;
        }
    }

    juce::String toJson (const model::chains::ChainSet& set)
    {
        auto* root = new juce::DynamicObject();
        juce::var builtInRoot;
        if (juce::JSON::parse (builtInText(), builtInRoot).wasOk())
            root->setProperty ("about", builtInRoot["about"]);
        root->setProperty ("version", 1);
        juce::Array<juce::var> buses;
        for (const auto& b : set.buses)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", juce::String::fromUTF8 (b.id.c_str()));
            o->setProperty ("name", juce::String::fromUTF8 (b.name.c_str()));
            o->setProperty ("inserts", stepsJson (b.inserts));
            buses.add (juce::var (o));
        }
        root->setProperty ("buses", buses);
        juce::Array<juce::var> chains;
        for (const auto& c : set.chains)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("role", juce::String::fromUTF8 (c.role.c_str()));
            if (! c.bus.empty())
                o->setProperty ("bus", juce::String::fromUTF8 (c.bus.c_str()));
            if (std::abs (c.pan) > 0.0001f)
                o->setProperty ("pan", std::round (static_cast<double> (c.pan) * 1000.0) / 1000.0);
            if (c.mono)
                o->setProperty ("mono", true);
            o->setProperty ("trimTargetDb", std::round (static_cast<double> (c.trimTargetDb) * 10.0) / 10.0);
            o->setProperty ("inserts", stepsJson (c.inserts));
            juce::Array<juce::var> sends;
            for (const auto& snd : c.sends)
            {
                auto* so = new juce::DynamicObject();
                if (! snd.bus.empty())
                    so->setProperty ("bus", juce::String::fromUTF8 (snd.bus.c_str()));
                if (! snd.returnId.empty())
                    so->setProperty ("return", juce::String::fromUTF8 (snd.returnId.c_str()));   // ADR-0103
                if (snd.isThrow)
                    so->setProperty ("throw", true);
                so->setProperty ("levelDb", std::round (static_cast<double> (snd.levelDb) * 10.0) / 10.0);
                if (snd.preFader)
                    so->setProperty ("preFader", true);
                sends.add (juce::var (so));
            }
            if (! sends.isEmpty())
                o->setProperty ("sends", sends);
            chains.add (juce::var (o));
        }
        root->setProperty ("chains", chains);
        return juce::JSON::toString (juce::var (root));
    }

    juce::Result saveUserFile (const juce::File& folder, const model::chains::ChainSet& set)
    {
        if (! folder.createDirectory())
            return juce::Result::fail ("Cannot make the folder " + folder.getFullPathName());
        const auto file = userFile (folder);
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

    juce::File userFile (const juce::File& folder) { return folder.getChildFile (fileName); }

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
}
