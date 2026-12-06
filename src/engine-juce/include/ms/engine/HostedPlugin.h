#pragma once

#include <ms/engine/AudioEngine.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>

namespace ms::engine
{
    /** One loaded plugin, whatever its format. The engine only talks to this interface.

        Threading contract (matches VST3 and CLAP rules):
        - Construction, prepare(), release(), createEditor() and destruction happen on
          the message (main) thread.
        - process() runs on the audio thread, only between prepare() and release().
        - The engine guarantees that process() is never running while prepare(),
          release() or the destructor run. */
    class HostedPlugin
    {
    public:
        virtual ~HostedPlugin() = default;

        [[nodiscard]] virtual PluginInfo info() const = 0;

        /** Allocates everything process() needs. Returns false with a reason on failure. */
        virtual bool prepare (double sampleRate, int maximumBlockSize, std::string& error) = 0;
        virtual void release() = 0;

        /** Real-time safe. channels holds the input (for effects) and receives the
            stereo output. numSamples is never larger than the prepared maximum. */
        virtual void process (float* const* channels, int numChannels, int numSamples,
                              const juce::MidiBuffer& midi) noexcept = 0;

        /** Returns nullptr if the plugin has no editor or it cannot be embedded.
            The editor must be destroyed before the plugin. */
        [[nodiscard]] virtual std::unique_ptr<juce::Component> createEditor() = 0;
    };

    /** Loads the plugin file and picks its first instrument (or first plugin).
        Chooses the format from the file: .clap -> our CLAP host, anything else -> JUCE
        (VST3, AU, LV2). Message thread only. Returns nullptr and sets error on failure. */
    [[nodiscard]] std::unique_ptr<HostedPlugin> loadPluginFile (const std::filesystem::path& file,
                                                                double sampleRate, int blockSize,
                                                                std::string& error);
}
