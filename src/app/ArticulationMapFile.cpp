#include "ArticulationMapFile.h"

#include <algorithm>
#include <cmath>

namespace ms::app::articulationMaps
{
    namespace art = model::articulation;

    namespace
    {
        std::string str (const juce::var& v) { return v.isVoid() ? std::string() : v.toString().toStdString(); }

        double num (const juce::var& v, double fallback)
        {
            if (v.isInt() || v.isInt64() || v.isDouble())
                return static_cast<double> (v);
            if (v.isString() && v.toString().trim().containsOnly ("-+.0123456789"))
                return v.toString().getDoubleValue();
            return fallback;
        }

        std::optional<art::Step> stepFrom (const juce::var& v, const juce::String& where, juce::StringArray& problems)
        {
            const auto type = v["type"].toString().trim().toLowerCase();
            art::Step s;
            if (type == "cc")
            {
                s.kind = art::Step::Kind::cc;
                s.number = static_cast<int> (num (v["cc"], -1));
                s.value = static_cast<int> (num (v["value"], -1));
                if (s.number < 0 || s.number > 127 || s.value < 0 || s.value > 127)
                {
                    problems.add (where + ": a CC step needs cc and value from 0 to 127.");
                    return std::nullopt;
                }
                return s;
            }
            if (type == "note")
            {
                s.kind = art::Step::Kind::note;
                const auto& pitch = v["pitch"];
                s.number = pitch.isString() ? art::keyFromName (pitch.toString().trim().toStdString()) : static_cast<int> (num (pitch, -1));
                s.value = static_cast<int> (num (v["velocity"], 100));
                if (s.number < 0 || s.number > 127)
                {
                    problems.add (where + ": the key switch pitch \"" + pitch.toString() + "\" is not a note from C-1 to G9.");
                    return std::nullopt;
                }
                s.value = std::clamp (s.value, 1, 127);
                return s;
            }
            if (type == "program")
            {
                s.kind = art::Step::Kind::program;
                s.number = static_cast<int> (num (v["program"], num (v["value"], -1)));
                if (s.number < 0 || s.number > 127)
                {
                    problems.add (where + ": a program step needs a program from 0 to 127.");
                    return std::nullopt;
                }
                return s;
            }
            problems.add (where + ": unknown step type \"" + v["type"].toString() + "\" (use cc, note or program).");
            return std::nullopt;
        }

        std::vector<art::Step> stepsFrom (const juce::var& v, const juce::String& where, juce::StringArray& problems)
        {
            std::vector<art::Step> out;
            if (const auto* list = v.getArray())
                for (int i = 0; i < list->size(); ++i)
                    if (auto s = stepFrom ((*list)[i], where + " step " + juce::String (i + 1), problems))
                        out.push_back (*s);
            return out;
        }

        juce::var stepVar (const art::Step& s)
        {
            auto* o = new juce::DynamicObject();
            switch (s.kind)
            {
                case art::Step::Kind::cc:
                    o->setProperty ("type", "cc");
                    o->setProperty ("cc", s.number);
                    o->setProperty ("value", s.value);
                    break;
                case art::Step::Kind::note:
                    o->setProperty ("type", "note");
                    o->setProperty ("pitch", s.number);
                    o->setProperty ("velocity", s.value);
                    break;
                case art::Step::Kind::program:
                    o->setProperty ("type", "program");
                    o->setProperty ("program", s.number);
                    break;
            }
            return juce::var (o);
        }

        juce::var stepsVar (const std::vector<art::Step>& steps)
        {
            juce::Array<juce::var> list;
            for (const auto& s : steps)
                list.add (stepVar (s));
            return list;
        }
    }

    std::optional<art::Map> fromVar (const juce::var& root, juce::StringArray& problems)
    {
        const auto* entries = root["articulations"].getArray();
        if (! root.isObject() || entries == nullptr)
        {
            problems.add ("This is not an articulation map: it has no \"articulations\" list.");
            return std::nullopt;
        }
        art::Map map;
        map.name = str (root["instrument"]);
        if (const auto* groups = root["groups"].getArray())
            for (const auto& g : *groups)
            {
                const auto id = str (g["id"]);
                if (id.empty())
                {
                    problems.add ("A group without an id was left out.");
                    continue;
                }
                map.groups.push_back ({ id, g["exclusive"].isVoid() ? true : static_cast<bool> (g["exclusive"]) });
            }
        for (int i = 0; i < entries->size(); ++i)
        {
            const auto& e = (*entries)[i];
            art::Articulation a;
            a.id = str (e["canonicalId"]);
            if (a.id.empty())
                a.id = str (e["id"]);
            const auto where = "Articulation " + juce::String (i + 1) + (a.id.empty() ? juce::String() : " (" + juce::String (a.id) + ")");
            if (a.id.empty())
            {
                problems.add (where + " has no canonicalId and was left out.");
                continue;
            }
            if (map.find (a.id) != nullptr)
            {
                problems.add (where + " repeats an id and was left out.");
                continue;
            }
            a.label = str (e["label"]);
            if (a.label.empty())
                a.label = a.id;
            a.group = str (e["group"]);
            if (map.group (a.group) == nullptr)
            {
                // An unnamed or unknown group: techniques by default, so it still switches.
                if (a.group.empty())
                    a.group = "technique";
                if (map.group (a.group) == nullptr)
                    map.groups.push_back ({ a.group, true });
            }
            a.colour = str (e["color"]);
            a.remoteTrigger = str (e["remoteTrigger"]);
            a.fallback = str (e["fallbackCanonicalId"]);
            a.timingOffsetMs = std::clamp (num (e["timingOffsetMs"], 0.0), -500.0, 500.0);
            a.midi2Attribute = static_cast<int> (num (e["midi2AttributeId"], -1));
            a.on = stepsFrom (e["activationSequence"], where, problems);
            a.off = stepsFrom (e["offSequence"], where, problems);
            const auto& m = e["modifiers"];
            a.channel = std::clamp (static_cast<int> (num (m["channel"], 0)), 0, 16);
            a.velocityScale = static_cast<float> (std::clamp (num (m["velocityScale"], 1.0), 0.0, 4.0));
            a.lengthPercent = static_cast<float> (std::clamp (num (m["lengthPercent"], 100.0), 1.0, 400.0));
            map.articulations.push_back (std::move (a));
        }
        return map;
    }

    std::optional<art::Map> parse (const juce::String& json, juce::StringArray& problems)
    {
        juce::var root;
        if (const auto result = juce::JSON::parse (json, root); result.failed())
        {
            problems.add ("The file is not valid JSON: " + result.getErrorMessage());
            return std::nullopt;
        }
        return fromVar (root, problems);
    }

    juce::var toVar (const art::Map& map)
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("schemaVersion", "1.0");
        root->setProperty ("instrument", juce::String::fromUTF8 (map.name.c_str()));
        juce::Array<juce::var> groups;
        for (const auto& g : map.groups)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("id", juce::String::fromUTF8 (g.id.c_str()));
            o->setProperty ("exclusive", g.exclusive);
            groups.add (juce::var (o));
        }
        root->setProperty ("groups", groups);
        juce::Array<juce::var> list;
        for (const auto& a : map.articulations)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("canonicalId", juce::String::fromUTF8 (a.id.c_str()));
            o->setProperty ("label", juce::String::fromUTF8 (a.label.c_str()));
            o->setProperty ("group", juce::String::fromUTF8 (a.group.c_str()));
            if (! a.colour.empty())         o->setProperty ("color", juce::String::fromUTF8 (a.colour.c_str()));
            if (! a.remoteTrigger.empty())  o->setProperty ("remoteTrigger", juce::String::fromUTF8 (a.remoteTrigger.c_str()));
            if (a.timingOffsetMs != 0.0)    o->setProperty ("timingOffsetMs", a.timingOffsetMs);
            if (a.midi2Attribute >= 0)      o->setProperty ("midi2AttributeId", a.midi2Attribute);
            if (! a.fallback.empty())       o->setProperty ("fallbackCanonicalId", juce::String::fromUTF8 (a.fallback.c_str()));
            o->setProperty ("activationSequence", stepsVar (a.on));
            o->setProperty ("offSequence", stepsVar (a.off));
            auto* m = new juce::DynamicObject();
            m->setProperty ("channel", a.channel);
            m->setProperty ("velocityScale", static_cast<double> (a.velocityScale));
            m->setProperty ("lengthPercent", static_cast<double> (a.lengthPercent));
            o->setProperty ("modifiers", juce::var (m));
            list.add (juce::var (o));
        }
        root->setProperty ("articulations", list);
        return juce::var (root);
    }

    juce::String toJson (const art::Map& map) { return juce::JSON::toString (toVar (map)); }

    void learnFallbacks (const art::Map& map, std::map<std::string, std::string>& learnt)
    {
        for (const auto& a : map.articulations)
            if (! a.fallback.empty() && a.fallback != a.id)
                learnt.emplace (a.id, a.fallback);
    }
}
