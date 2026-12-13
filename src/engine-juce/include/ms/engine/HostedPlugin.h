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

    /** Where the song is, for plugins that follow the host: tempo-synced delays and LFOs,
        arpeggiators, step sequencers. Positions are in beats (quarter notes) and seconds from
        the song start, at the first sample of the block. Audit H2. */
    struct HostTransport
    {
        bool playing = false;
        bool recording = false;
        bool looping = false;
        double bpm = 120.0;
        double beat = 0.0;            ///< song position in quarter notes (negative during a count-in)
        double seconds = 0.0;         ///< the same position in seconds
        std::int64_t samples = 0;     ///< the same position in samples at the device rate
        double barStartBeat = 0.0;    ///< where the current bar began
        int barNumber = 0;            ///< 0 for the first bar
        int timeSigNumerator = 4;
        int timeSigDenominator = 4;
        double loopStartBeat = 0.0, loopEndBeat = 0.0;
        double loopStartSeconds = 0.0, loopEndSeconds = 0.0;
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

        /** Message thread. True once after the plugin reported that its latency changed, so the
            player can redo delay compensation (audit H5). */
        virtual bool takeLatencyChanged() noexcept { return false; }

        /** Audio thread, before each process(): where the song is for that block. A plugin that
            never receives this sees a stopped transport at 120 BPM in 4/4. */
        virtual void setTransport (const HostTransport& /*transport*/) noexcept {}

        /** Audio thread, before each process() of an effect: the key (sidechain) signal for that
            block, numSamples long, or nullptrs for none. It reaches the plugin's second audio input
            when it has one (audit H6). The pointers are only valid for the next process(). */
        virtual void setSidechain (const float* /*left*/, const float* /*right*/) noexcept {}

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
        /** Any thread (the player calls it on the audio thread): sets a parameter (normalized) for
            the next block. The last value set before a block wins. */
        virtual void setParameter (int /*index*/, float /*normalized*/) noexcept {}
        /** True when the plugin takes per-note pan, tuning and modulation as note expressions
            (CLAP plugins that use CLAP notes, ADR-0105). The player then sends them. */
        [[nodiscard]] virtual bool takesNoteExpressions() const noexcept { return false; }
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
