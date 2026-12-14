#include "ms/engine/TrackFreeze.h"
#include "ms/engine/ProjectPlayer.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <map>
#include <set>

namespace ms::engine
{
    namespace
    {
        constexpr int renderBlock = 512;

        /** The song reduced to one track's pattern clips through a transparent mixer. */
        model::Project neutralSong (const model::Project& song, const model::Track& track)
        {
            auto r = song;
            r.clearListeners();
            auto only = track;
            only.clips.erase (std::remove_if (only.clips.begin(), only.clips.end(),
                                              [] (const model::Clip& c) { return c.kind != model::ClipKind::pattern; }),
                              only.clips.end());
            only.muted = only.solo = only.frozen = false;
            only.frozenStems.clear();
            r.tracks = { only };
            r.loopEnabled = false;
            r.automation.clear();
            for (auto& ch : r.mixer)
            {
                ch.volume = 1.0f;
                ch.pan = 0.0f;
                ch.muted = ch.solo = false;
                ch.effects.clear();
                ch.sends.clear();
                ch.output = 0;
                ch.eq = {};                 // the channel's own controls are playback's job too (ADR-0069)
                ch.invertPolarity = ch.swapSides = false;
                ch.separation = 0.0f;
                ch.delayMs = 0.0f;
            }
            return r;
        }

        int channelOf (const model::Project& song, const model::Instrument& inst)
        {
            return inst.mixerChannel >= 0 && inst.mixerChannel < static_cast<int> (song.mixer.size()) ? inst.mixerChannel : 0;
        }
    }

    FreezeResult renderFrozenStems (const model::Project& song, model::Id trackId, double sampleRate,
                                    const juce::File& folder, double tailSeconds, const std::function<bool()>& cancelled,
                                    const PluginLoadPolicy& pluginPolicy)
    {
        FreezeResult result;
        const auto found = std::find_if (song.tracks.begin(), song.tracks.end(), [trackId] (const auto& t) { return t.id == trackId; });
        const auto* track = found != song.tracks.end() ? &*found : nullptr;
        if (track == nullptr)
        {
            result.error = "That track no longer exists.";
            return result;
        }
        if (sampleRate < 8000.0)
            sampleRate = 48000.0;

        // Span of the pattern clips, and the channels their instruments feed.
        double start = -1.0, end = 0.0;
        std::set<model::Id> used;
        for (const auto& clip : track->clips)
        {
            if (clip.kind != model::ClipKind::pattern || clip.lengthBeats <= 0.0)
                continue;
            const auto* pattern = song.findPattern (clip.patternId);
            if (pattern == nullptr)
                continue;
            start = start < 0.0 ? clip.startBeat : std::min (start, clip.startBeat);
            end = std::max (end, clip.endBeat());
            for (const auto& [id, lane] : pattern->steps)
                if (std::any_of (lane.begin(), lane.end(), [] (auto v) { return v != 0; }))
                    used.insert (id);
            for (const auto& [id, notes] : pattern->notes)
                if (! notes.empty())
                    used.insert (id);
        }

        std::set<int> channels;
        for (const auto& inst : song.instruments)
            if (used.count (inst.id) != 0)
                channels.insert (channelOf (song, inst));

        if (start < 0.0 || channels.empty())
        {
            result.error = "\"" + track->name + "\" has no pattern clips with notes to freeze.";
            return result;
        }

        if (! folder.isDirectory() && ! folder.createDirectory())
        {
            result.error = "Could not create " + folder.getFullPathName().toStdString();
            return result;
        }

        const auto base = neutralSong (song, *track);
        const auto bpm = std::clamp (song.bpm, 20.0, 999.0);
        const auto totalSamples = static_cast<juce::int64> (((end - start) * 60.0 / bpm + tailSeconds) * sampleRate);
        result.seconds = static_cast<double> (totalSamples) / sampleRate;
        const auto stamp = juce::Uuid().toString().substring (0, 8);

        auto failAndClean = [&result] (std::string why)
        {
            for (const auto& stem : result.stems)
                juce::File (juce::String::fromUTF8 (stem.file.c_str())).deleteFile();
            result.stems.clear();
            result.error = std::move (why);
            return result;
        };

        for (const auto channel : channels)
        {
            // Only the instruments that feed this channel sound in this pass.
            auto pass = base;
            for (auto& inst : pass.instruments)
                if (channelOf (pass, inst) != channel)
                    inst.muted = true;

            const auto name = juce::File::createLegalFileName (juce::String::fromUTF8 (track->name.c_str()))
                              + " freeze " + stamp + " ch" + juce::String (channel) + ".wav";
            const auto file = folder.getChildFile (name);

            ProjectPlayer player;
            player.setPluginLoadPolicy (pluginPolicy);
            player.prepare (sampleRate, renderBlock);
            player.setMetronome (false);
            player.setProject (pass);
            if (const auto problems = player.problems(); ! problems.empty())
                return failAndClean ("Cannot freeze: " + problems.front());
            // Settle the faders first: a new player ramps its gains up over the first block,
            // and that ramp must not end up in the stem (playback applies its own).
            {
                juce::AudioBuffer<float> warm (2, renderBlock);
                const juce::MidiBuffer none;
                for (int i = 0; i < 4; ++i)
                {
                    warm.clear();
                    player.process (warm.getArrayOfWritePointers(), 2, renderBlock, none);
                }
            }
            player.setPlayheadBeat (start);
            player.play();

            std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
            if (stream == nullptr)
                return failAndClean ("Cannot write " + file.getFullPathName().toStdString());
            juce::WavAudioFormat wav;
            auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}
                                                           .withSampleRate (sampleRate)
                                                           .withNumChannels (2)
                                                           .withBitsPerSample (32)
                                                           .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
            if (writer == nullptr)
                return failAndClean ("Could not create a WAV writer.");
            result.stems.push_back ({ channel, file.getFullPathName().toStdString(), start });

            juce::AudioBuffer<float> buffer (2, renderBlock);
            const juce::MidiBuffer none;
            for (juce::int64 done = 0; done < totalSamples; done += renderBlock)
            {
                if (cancelled && cancelled())
                {
                    writer.reset();
                    return failAndClean ("Freeze cancelled.");
                }
                const auto n = static_cast<int> (std::min<juce::int64> (renderBlock, totalSamples - done));
                buffer.clear();
                if (player.playheadBeat() >= end && player.isPlaying())
                    player.stop();  // clips over: notes release, tails ring into the stem
                player.process (buffer.getArrayOfWritePointers(), 2, n, none);
                if (! writer->writeFromAudioSampleBuffer (buffer, 0, n))
                {
                    writer.reset();
                    return failAndClean ("Could not write " + file.getFullPathName().toStdString() + " (disk full?)");
                }
            }
            writer.reset();
        }
        return result;
    }
}
