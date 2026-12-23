#include "Studio.h"

#include "AppLog.h"
#include "ProjectFile.h"

#include <ms/model/Roles.h>

#include <cmath>

namespace ms::app
{
    void Studio::reloadSignalChains()
    {
        juce::StringArray problems;
        personalRoles.clear();
        if (factoryRouting)
        {
            auto layered = signalChains::loadLayered (signalChainsFolder(), problems);
            chainSet = std::move (layered.set);
            personalRoles = std::move (layered.personalRoles);
            juce::StringArray sameFile;   // loadLayered() has reported them
            earlierSet = signalChains::load (signalChainsFolder(), sameFile);
        }
        else
            chainSet = signalChains::load (signalChainsFolder(), problems);
        for (const auto& p : problems)
            applog::write ("Signal chains: " + p);
        if (! problems.isEmpty())
            setMessage ("Your signal chains file has " + juce::String (problems.size()) + (problems.size() == 1 ? " problem" : " problems")
                        + "; the rest loaded. First: " + problems[0]);
    }

    void Studio::setFactoryRouting (bool on)
    {
        if (factoryRouting == on)
            return;
        factoryRouting = on;
        reloadSignalChains();
    }

    void Studio::noteMissingKeys()
    {
        const auto missing = model::chains::missingKeys (song);
        if (missing.size() > keysMissing)
        {
            const auto& last = missing.back();
            const auto role = model::roles::fromId (last.role);
            keyWarning = juce::String::fromUTF8 (song.mixer[static_cast<size_t> (last.channel)].name.c_str()) + ": an effect is off because no "
                       + (role ? juce::String (model::roles::info (*role).name) : juce::String (last.role)) + " channel keys it. Choose one in its sidechain menu.";
        }
        keysMissing = missing.size();
    }

    juce::String Studio::describe (const model::chains::Report& r) const
    {
        juce::StringArray parts;
        auto names = [this] (const std::vector<int>& channels)
        {
            juce::StringArray n;
            for (const auto c : channels)
                if (c > 0 && c < static_cast<int> (song.mixer.size()))
                    n.add (juce::String::fromUTF8 (song.mixer[static_cast<size_t> (c)].name.c_str()));
            return n.joinIntoString (", ");
        };
        if (! r.chained.empty())
            parts.add ("Loaded the " + juce::String (r.chained.size() == 1 ? "chain" : "chains") + " on " + names (r.chained));
        if (! r.busesMade.empty())
            parts.add ("made " + names (r.busesMade));
        if (! r.routed.empty() && r.chained.empty())
            parts.add ("routed " + names (r.routed) + " to the default buses");
        auto text = parts.joinIntoString ("; ");
        if (! r.notices.empty())
            text << ". " << juce::String (r.notices.front());
        if (text.isNotEmpty())
            text << " (one undo step)";
        return text;
    }

    std::string Studio::pluginNamed (const std::string& name) const
    {
        const auto wanted = juce::String::fromUTF8 (name.c_str());
        for (const auto& entry : plugins.entries())
            if (entry.usable() && ! entry.isInstrument && entry.name.equalsIgnoreCase (wanted))
                return entry.path.toStdString();
        return {};
    }

    model::chains::SwitchReport Studio::finishSwitch (model::Project before, model::chains::SwitchReport report)
    {
        for (const auto& n : report.notices)
            applog::write ("Signal chains: " + juce::String::fromUTF8 (n.c_str()));
        if (report.changedSomething())
        {
            checkpointFrom (std::move (before));
            changed();
        }
        if (! report.notices.empty())
            setMessage (juce::String::fromUTF8 (report.notices.front().c_str()));
        return report;
    }

    juce::StringArray Studio::newRoleChanges() const
    {
        juce::StringArray out;
        if (song.roleRules == model::RoleRules::catalog)
            return out;
        auto copy = song;
        copy.clearListeners();
        copy.roleRules = model::RoleRules::catalog;
        const auto name = [] (model::roles::Role r) { return r == model::roles::Role::none ? juce::String ("no role") : juce::String (model::roles::info (r).name); };
        for (int c = 1; c < static_cast<int> (song.mixer.size()); ++c)
        {
            const auto now = model::roles::channelRole (song, c).role, then = model::roles::channelRole (copy, c).role;
            if (now != then)
                out.add (juce::String::fromUTF8 (song.mixer[static_cast<size_t> (c)].name.c_str()) + ": " + name (now) + " becomes " + name (then));
        }
        return out;
    }

    core::Result Studio::saveCopyWithNewRoles (const juce::File& target)
    {
        if (target.exists())
            return core::Result::failure ("There is already a file with that name.");
        syncPluginStates();
        auto copy = song;
        copy.clearListeners();
        copy.roleRules = model::RoleRules::catalog;
        auto result = saveProject (copy, target, songExtras());
        if (result.ok())
            setMessage ("Saved " + target.getFileName() + ". This song is unchanged.");
        return result;
    }

    Studio::SwitchPreview Studio::previewSwitch (int channel, const model::chains::ChainPick& pick, model::chains::Options options) const
    {
        SwitchPreview out { {}, song };
        out.after.clearListeners();
        out.report = model::chains::switchChain (out.after, signalChains::factory(), channel, pick, true, std::move (options),
                                                 [this] (const std::string& name) { return pluginNamed (name); },
                                                 signalChains::effectFacts());
        return out;
    }

    Studio::SwitchPreview Studio::previewReturn (const std::string& returnId, const std::string& variantId) const
    {
        SwitchPreview out { {}, song };
        out.after.clearListeners();
        out.report = model::chains::switchReturn (out.after, signalChains::factory(), returnId, variantId, true,
                                                  [this] (const std::string& name) { return pluginNamed (name); },
                                                  signalChains::effectFacts());
        return out;
    }

    Studio::SwitchPreview Studio::previewOwnChain (int channel, model::chains::Options options) const
    {
        SwitchPreview out { {}, song };
        out.after.clearListeners();
        static_cast<model::chains::Report&> (out.report) = model::chains::applyFactory (out.after, chainSet, { channel }, std::move (options),
                                                                                         [this] (const std::string& name) { return pluginNamed (name); });
        if (! out.report.changedSomething() && ! out.report.refused)
        {
            out.report.refused = true;
            out.report.notices = { "Your own chain loads only on a channel with no effects and no factory chain." };
        }
        return out;
    }

    model::chains::SwitchReport Studio::applyOwnChain (int channel, model::chains::Options options)
    {
        auto wanted = previewOwnChain (channel, std::move (options));
        auto before = song;
        if (! wanted.report.refused)
            song.adopt (std::move (wanted.after));
        return finishSwitch (std::move (before), std::move (wanted.report));
    }

    model::chains::SwitchReport Studio::switchChain (int channel, const model::chains::ChainPick& pick, bool yes, model::chains::Options options)
    {
        auto before = song;
        return finishSwitch (std::move (before), model::chains::switchChain (song, signalChains::factory(), channel, pick, yes, std::move (options),
                                                                             [this] (const std::string& name) { return pluginNamed (name); },
                                                                             signalChains::effectFacts()));
    }

    model::chains::SwitchReport Studio::switchReturn (const std::string& returnId, const std::string& variantId, bool yes)
    {
        auto before = song;
        return finishSwitch (std::move (before), model::chains::switchReturn (song, signalChains::factory(), returnId, variantId, yes,
                                                                              [this] (const std::string& name) { return pluginNamed (name); },
                                                                              signalChains::effectFacts()));
    }

    model::chains::Report Studio::applySignalChains (const std::vector<int>& channels, model::chains::Options options)
    {
        const auto findPlugin = [this] (const std::string& name) { return pluginNamed (name); };
        auto report = factoryRoutingHere() ? model::chains::applyFactory (song, signalChains(), channels, options, findPlugin)
                                           : model::chains::apply (song, signalChains(), channels, options, findPlugin);
        for (const auto& n : report.notices)
            applog::write ("Signal chains: " + juce::String::fromUTF8 (n.c_str()));
        if (report.changedSomething())
        {
            changed();
            setMessage (describe (report));
        }
        else if (report.refused)
            setMessage (juce::String::fromUTF8 (report.notices.front().c_str()));
        return report;
    }

    void Studio::autoChainNewChannels (size_t mixerSizeBefore)
    {
        if (! autoChains)
            return;
        std::vector<int> fresh;
        for (auto c = std::max<size_t> (1, mixerSizeBefore); c < song.mixer.size(); ++c)
            fresh.push_back (static_cast<int> (c));
        if (! fresh.empty())
            (void) applySignalChains (fresh);
    }

    void Studio::setUpSignalChains (model::chains::Options options)
    {
        auto before = song;
        std::vector<int> all;
        for (int c = 1; c < static_cast<int> (song.mixer.size()); ++c)
            all.push_back (c);
        const auto report = applySignalChains (all, options);
        if (report.changedSomething())
            checkpointFrom (std::move (before));
        else
            setMessage (report.notices.empty() ? juce::String ("Nothing to set up: every channel with a role already has effects, sends or a bus of its own.")
                                               : juce::String::fromUTF8 (report.notices.front().c_str()));
    }

    void Studio::audioImported (model::Id clipId, std::shared_ptr<const engine::AudioAsset> asset)
    {
        // A clip on a channel of its own that nothing set up yet: its role's chain and level.
        model::Track* track = nullptr;
        (void) song.findClip (clipId, &track);
        const auto channel = track != nullptr ? track->mixerChannel : -1;
        if (autoChains && track != nullptr && track->clips.size() == 1
            && (factoryRoutingHere() ? model::chains::takesFactoryChain (song, channel) : model::chains::untouched (song, channel)))
        {
            const auto role = model::roles::channelRole (song, channel).role;
            const auto* chain = signalChains().chainForRole (role);
            const auto report = applySignalChains ({ channel });
            if (chain != nullptr && report.changedSomething() && asset != nullptr && asset->buffer.getNumSamples() > 0)
            {
                if (auto* clip = song.findClip (clipId))
                {
                    clip->gain = model::chains::activeTrimGain (asset->buffer.getArrayOfReadPointers(),
                                                                asset->buffer.getNumChannels(),
                                                                asset->buffer.getNumSamples(),
                                                                asset->sampleRate,
                                                                chain->trimTargetDb);
                    changed();
                }
            }
        }
        if (onAudioImported && asset != nullptr)
            onAudioImported (clipId, std::move (asset));
    }
}
