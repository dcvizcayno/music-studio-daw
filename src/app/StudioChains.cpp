#include "Studio.h"

#include "AppLog.h"

#include <ms/model/Roles.h>

#include <cmath>

namespace ms::app
{
    void Studio::reloadSignalChains()
    {
        juce::StringArray problems;
        chainSet = signalChains::load (signalChainsFolder(), problems);
        for (const auto& p : problems)
            applog::write ("Signal chains: " + p);
        if (! problems.isEmpty())
            setMessage ("Your signal chains file has " + juce::String (problems.size()) + (problems.size() == 1 ? " problem" : " problems")
                        + "; the rest loaded. First: " + problems[0]);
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

    model::chains::Report Studio::applySignalChains (const std::vector<int>& channels, model::chains::Options options)
    {
        const auto findPlugin = [this] (const std::string& name) -> std::string
        {
            const auto wanted = juce::String::fromUTF8 (name.c_str());
            for (const auto& entry : plugins.entries())
                if (entry.usable() && ! entry.isInstrument && entry.name.equalsIgnoreCase (wanted))
                    return entry.path.toStdString();
            return {};
        };
        auto report = model::chains::apply (song, chainSet, channels, options, findPlugin);
        for (const auto& n : report.notices)
            applog::write ("Signal chains: " + juce::String::fromUTF8 (n.c_str()));
        if (report.changedSomething())
        {
            changed();
            setMessage (describe (report));
        }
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
        if (autoChains && track != nullptr && track->clips.size() == 1 && model::chains::untouched (song, channel))
        {
            const auto role = model::roles::channelRole (song, channel).role;
            const auto* chain = role != model::roles::Role::none ? chainSet.chainFor (model::roles::info (role).id) : nullptr;
            const auto report = applySignalChains ({ channel });
            if (chain != nullptr && report.changedSomething() && asset != nullptr && asset->buffer.getNumSamples() > 0)
            {
                // Average level over the first 30 seconds, all channels.
                const auto frames = std::min (asset->buffer.getNumSamples(), static_cast<int> (asset->sampleRate * 30.0));
                double sum = 0.0;
                for (int ch = 0; ch < asset->buffer.getNumChannels(); ++ch)
                {
                    const auto* x = asset->buffer.getReadPointer (ch);
                    for (int i = 0; i < frames; ++i)
                        sum += static_cast<double> (x[i]) * x[i];
                }
                const auto mean = sum / std::max (1, frames * asset->buffer.getNumChannels());
                const auto rmsDb = mean > 1.0e-12 ? static_cast<float> (10.0 * std::log10 (mean)) : -200.0f;
                if (auto* clip = song.findClip (clipId))
                {
                    clip->gain = std::clamp (model::chains::trimGain (rmsDb, chain->trimTargetDb), 0.0f, 4.0f);
                    changed();
                }
            }
        }
        if (onAudioImported && asset != nullptr)
            onAudioImported (clipId, std::move (asset));
    }
}
