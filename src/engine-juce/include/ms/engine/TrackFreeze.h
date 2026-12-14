#pragma once

#include <ms/engine/PluginPolicy.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

#include <functional>
#include <string>
#include <vector>

namespace ms::engine
{
    struct FreezeResult
    {
        std::string error;                       ///< empty on success
        std::vector<model::FrozenStem> stems;    ///< one per mixer channel the track's instruments feed
        double seconds = 0.0;                    ///< length of each stem

        [[nodiscard]] bool ok() const noexcept { return error.empty(); }
    };

    /** Renders what a track's pattern clips play, offline, into one 32-bit float stereo
        WAV per mixer channel its instruments feed. Notes, instrument level and pan are
        baked in; mixer channels (fader, effects, sends, automation) are bypassed, so they
        stay live when the stems play. Each stem covers the clips plus `tailSeconds`.
        Plugin instruments are loaded fresh from the song (pass a song whose plugin
        states are current). Message thread; blocks while it renders.

        `cancelled` is polled between blocks; returning true stops and deletes the files. */
    [[nodiscard]] FreezeResult renderFrozenStems (const model::Project& song, model::Id trackId, double sampleRate,
                                                  const juce::File& folder, double tailSeconds = 4.0,
                                                  const std::function<bool()>& cancelled = {},
                                                  const PluginLoadPolicy& pluginPolicy = {});
}
