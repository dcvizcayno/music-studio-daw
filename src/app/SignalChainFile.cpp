#include "SignalChainFile.h"

#include "ChainData.h"

#include <ms/dsp/Effects.h>
#include <ms/model/Roles.h>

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

        /** One insert; empty string on success, otherwise what is wrong. */
        juce::String readStep (const juce::var& v, model::chains::Step& step)
        {
            if (! v.isObject())
                return "an insert is not an object";
            step.effect = str (v["effect"]).toStdString();
            step.label = str (v["label"]).toStdString();
            step.plugin = str (v["plugin"]).toStdString();
            step.bypassed = static_cast<bool> (v["bypassed"]);
            const auto type = dsp::effectTypeFromString (step.effect);
            if (! type)
                return "unknown effect \"" + juce::String (step.effect) + "\"";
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
                    if (const auto error = readStep (v, step); error.isNotEmpty())
                        problems.add (where + ": " + error + ", insert left out");
                    else
                        out.push_back (std::move (step));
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
                        send.levelDb = juce::jlimit (-60.0f, model::Send::maxLevelDb, number (s["levelDb"], -18.0f));
                        send.preFader = static_cast<bool> (s["preFader"]);
                        if (send.bus.empty())
                            problems.add (juce::String (chain.role) + ": a send without a bus was left out");
                        else
                            chain.sends.push_back (std::move (send));
                    }
                out.chains.push_back (std::move (chain));
            }
        return problems;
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
