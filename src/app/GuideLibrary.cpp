#include "GuideLibrary.h"

#include <GuideData.h>
#include <ms/model/Beats.h>

#include <set>

namespace ms::app::guides
{
    namespace
    {
        std::string text (const juce::var& v, const char* key)
        {
            return v[key].toString().trim().toStdString();
        }
    }

    juce::String parse (const juce::String& json, model::guides::Guide& out)
    {
        juce::var root;
        if (const auto result = juce::JSON::parse (json, root); result.failed())
            return "not valid JSON: " + result.getErrorMessage();
        if (! root.isObject())
            return "the file is not a JSON object";

        model::guides::Guide g;
        g.id = text (root, "id");
        g.title = text (root, "title");
        g.summary = text (root, "summary");
        g.topic = text (root, "topic");
        if (g.id.empty() || g.title.empty())
            return "a guide needs an id and a title";

        const auto* steps = root["steps"].getArray();
        if (steps == nullptr || steps->isEmpty())
            return "a guide needs at least one step";
        std::set<std::string> ids;
        for (const auto& sv : *steps)
        {
            model::guides::Step s;
            s.id = text (sv, "id");
            s.title = text (sv, "title");
            s.body = text (sv, "body");
            s.showMe = text (sv, "showMe");
            s.check = text (sv, "check");
            s.hint = text (sv, "hint");
            if (s.id.empty() || s.title.empty())
                return "every step needs an id and a title";
            if (! ids.insert (s.id).second)
                return "two steps share the id " + juce::String (s.id);
            if (! model::guides::isKnownCheck (s.check))
                return "step " + juce::String (s.id) + " has an unknown check: " + juce::String (s.check);
            if (const auto* actions = sv["actions"].getArray())
                for (const auto& av : *actions)
                {
                    model::guides::Action a { text (av, "id"), text (av, "label") };
                    if (a.id.empty() || a.label.empty())
                        return "step " + juce::String (s.id) + " has an action without an id or label";
                    s.actions.push_back (std::move (a));
                }
            g.steps.push_back (std::move (s));
        }
        out = std::move (g);
        return {};
    }

    std::vector<std::pair<juce::String, juce::String>> builtInFiles()
    {
        std::vector<std::pair<juce::String, juce::String>> files;
        for (int i = 0; i < GuideData::namedResourceListSize; ++i)
        {
            int size = 0;
            if (const auto* data = GuideData::getNamedResource (GuideData::namedResourceList[i], size))
                files.emplace_back (GuideData::getNamedResourceOriginalFilename (GuideData::namedResourceList[i]),
                                    juce::String::fromUTF8 (data, size));
        }
        return files;
    }

    const std::vector<model::guides::Guide>& builtIn()
    {
        static const std::vector<model::guides::Guide> list = []
        {
            // Menu order: the order the workflows are usually met in a song.
            static const char* const order[] { "beats", "synth", "mixing", "mastering" };
            std::vector<model::guides::Guide> all;
            for (const auto& [name, json] : builtInFiles())
            {
                model::guides::Guide g;
                if (parse (json, g).isEmpty())
                    all.push_back (std::move (g));
            }
            auto rank = [] (const model::guides::Guide& g)
            {
                for (int i = 0; i < 4; ++i)
                    if (g.topic == order[i])
                        return i;
                return 4;
            };
            std::stable_sort (all.begin(), all.end(), [&] (const auto& a, const auto& b) { return rank (a) < rank (b); });
            return all;
        }();
        return list;
    }

    const model::guides::Guide* find (const std::string& id)
    {
        for (const auto& g : builtIn())
            if (g.id == id)
                return &g;
        return nullptr;
    }

    bool isKnownView (const std::string& view)
    {
        static const std::set<std::string> views { "", "rack", "pianoRoll", "chords", "mixer", "takes", "audio", "looper",
                                                   "score", "routing", "master", "stage", "frequency", "arrangement" };
        return views.count (view) != 0;
    }

    bool isKnownAction (const std::string& action)
    {
        const auto colon = action.find (':');
        const auto name = action.substr (0, colon);
        const auto arg = colon == std::string::npos ? std::string() : action.substr (colon + 1);
        if (name == "addMasterEffect")
            return arg == "eq" || arg == "compressor" || arg == "limiter";
        if (name == "showDock")
            return ! arg.empty() && isKnownView (arg);
        if (name == "beatFeel")
            return model::beats::findFeel (arg) != nullptr;
        return arg.empty() && (name == "openLoudness" || name == "openExport" || name == "stagePlaceAll" || name == "findClashes"
                                || name == "openSynth" || name == "beatStarterKit" || name == "beatBackbeat"
                                || name == "beatFillEighths" || name == "beatBassFromKick" || name == "beatBuildSong");
    }
}
