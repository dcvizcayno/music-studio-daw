#pragma once

#include <ms/engine/AudioEngine.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace ms::engine
{
    /** One loaded plugin, whatever its format. The engine only talks to this interface.

        Threading contract (matches VST3 and CLAP rules):
        - Construction, prepare(), release(), createEditor() and destruction happen on
          the message (main) thread.
        - process() runs on the audio thread, only between prepare() and release().
        - The engine guarantees that process() is never running while prepare(),
          release() or the destructor run. */
    /** One automatable plugin parameter. Values cross this interface normalized to 0..1;
        each host maps them onto the plugin's own range. */
    struct PluginParameter
    {
        std::string id;          ///< stable id: the CLAP param id, or the JUCE parameter id
        std::string name;
        float defaultValue = 0.0f;   ///< normalized
        int steps = 0;               ///< 0 = continuous, otherwise the number of discrete values
    };

    class HostedPlugin
    {
    public:
        /** Larger plugin states are refused (protects memory and song files). */
        static constexpr std::uint64_t maxStateBytes = 64ull * 1024 * 1024;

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

        /** Message thread. Writes the plugin's complete state (sound, settings) in the
            plugin's own format. Returns false if the plugin cannot save its state. */
        virtual bool saveState (std::vector<std::uint8_t>& out) = 0;

        /** Message thread. Restores a state written by saveState() of the same plugin.
            Returns false if the plugin rejected it. */
        virtual bool loadState (const std::vector<std::uint8_t>& data) = 0;

        /** Message thread. The automatable parameters, in the plugin's order (index = position). */
        [[nodiscard]] virtual std::vector<PluginParameter> parameters() { return {}; }
        /** Message thread. A parameter's current value, normalized. */
        [[nodiscard]] virtual float parameterValue (int /*index*/) { return 0.0f; }
        /** Audio thread, before process(): sets a parameter (normalized) for the next block. */
        virtual void setParameter (int /*index*/, float /*normalized*/) noexcept {}
    };

    /** Which plugin to pick when one file holds several (a VST3 or CLAP bundle can carry
        an instrument and an effect). */
    enum class PluginRole { instrument, effect };

    /** Loads the plugin file and picks its first plugin of `prefer` (or its first plugin).
        Chooses the format from the file: .clap -> our CLAP host, anything else -> JUCE
        (VST3, AU, LV2). Message thread only. Returns nullptr and sets error on failure.
        The role is only a preference: check info().isInstrument for what was loaded. */
    [[nodiscard]] std::unique_ptr<HostedPlugin> loadPluginFile (const std::filesystem::path& file,
                                                                double sampleRate, int blockSize,
                                                                std::string& error,
                                                                PluginRole prefer = PluginRole::instrument);
}
