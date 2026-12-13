#pragma once

#include <ms/engine/HostedPlugin.h>

#include <clap/clap.h>

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <array>
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <thread>
#include <vector>

namespace ms::engine
{
    /** Our own CLAP host adapter, built on the MIT-licensed CLAP headers.

        Scope (Phase 0 spike 2): load a .clap file, instantiate its first instrument (or
        first plugin), process audio with note/MIDI input, embed its editor, timers and
        (on Linux) file descriptor callbacks, automatable parameters (values sent as
        CLAP_EVENT_PARAM_VALUE at the start of a block). Not yet: parameter rescans,
        restart requests, multiple note/audio ports beyond the main ones, transport. */
    class ClapPluginHost final : public HostedPlugin
    {
    public:
        static std::unique_ptr<ClapPluginHost> load (const std::filesystem::path& file, std::string& error,
                                                     PluginRole prefer = PluginRole::instrument);

        ~ClapPluginHost() override;

        [[nodiscard]] PluginInfo info() const override;
        bool prepare (double sampleRate, int maximumBlockSize, std::string& error) override;
        void release() override;
        void process (float* const* channels, int numChannels, int numSamples, const juce::MidiBuffer& midi) noexcept override;
        [[nodiscard]] std::unique_ptr<juce::Component> createEditor() override;
        bool saveState (std::vector<std::uint8_t>& out) override;
        bool loadState (const std::vector<std::uint8_t>& data) override;
        [[nodiscard]] std::vector<PluginParameter> parameters() override;
        [[nodiscard]] float parameterValue (int index) override;
        void setParameter (int index, float normalized) noexcept override;
        void setTransport (const HostTransport& transport) noexcept override;
        void setSidechain (const float* left, const float* right) noexcept override;
        bool takeLatencyChanged() noexcept override { return latencyChanged.exchange (false); }
        [[nodiscard]] bool takesNoteExpressions() const noexcept override { return sendClapNotes; }

    private:
        struct Module;
        class Editor;
        class PluginTimer;
        class MainThreadPoller;
        struct HostCallbacks;

        ClapPluginHost() = default;

        [[nodiscard]] static ClapPluginHost& from (const clap_host_t* host) noexcept;
        [[nodiscard]] bool isMainThread() const noexcept;
        bool buildEvents (const juce::MidiBuffer& midi, int numSamples) noexcept;
        void queryPorts();
        bool registerTimer (std::uint32_t periodMs, clap_id* id);
        bool unregisterTimer (clap_id id);

        // Module and instance
        std::shared_ptr<Module> module;
        clap_host_t host {};
        const clap_plugin_t* plugin = nullptr;
        const clap_plugin_descriptor_t* descriptor = nullptr;
        std::thread::id mainThreadId;

        // Plugin extensions (may be null)
        const clap_plugin_audio_ports_t* audioPortsExt = nullptr;
        const clap_plugin_note_ports_t* notePortsExt = nullptr;
        const clap_plugin_gui_t* guiExt = nullptr;
        const clap_plugin_latency_t* latencyExt = nullptr;
        const clap_plugin_timer_support_t* timerExt = nullptr;
        const clap_plugin_posix_fd_support_t* fdExt = nullptr;
        const clap_plugin_state_t* stateExt = nullptr;
        const clap_plugin_params_t* paramsExt = nullptr;

        // Automatable parameters, read once after init (fixed for the plugin's lifetime here).
        struct ParamInfo { clap_id id; void* cookie; double min, max, def; int steps; std::string name; };
        std::vector<ParamInfo> paramInfos;
        void queryParameters();
        // Values set for the next process() call, from any thread (audit M6): one slot per
        // parameter, NaN = nothing new; the last value set before the block wins. Sized with
        // paramInfos and never resized after that.
        std::unique_ptr<std::atomic<float>[]> pendingParams;
        std::atomic<bool> anyParamPending { false };
        static constexpr std::uint32_t maxParamEvents = 256;   // per block; the rest wait a block

        // Activation state
        bool active = false;
        bool processing = false;   // audio-thread owned while active
        double activeSampleRate = 0.0;
        int maxBlock = 0;
        std::int64_t steadyTime = 0;
        clap_event_transport_t transportEvent {};   // audio thread: set before each process()
        bool hasTransport = false;
        const float* sidechainLeft = nullptr;        // audio thread: set before each process()
        const float* sidechainRight = nullptr;
        int sidechainPort = -1;                      // the input port that takes the key, -1 = none

        // Audio ports: one buffer set per port, channel_count channels each.
        struct PortBuffers
        {
            std::vector<std::vector<float>> channelData;
            std::vector<float*> channelPointers;
        };
        std::vector<PortBuffers> inputPorts, outputPorts;
        std::vector<clap_audio_buffer_t> clapInputs, clapOutputs;

        // Note input: which dialect to send
        bool sendClapNotes = false;
        bool sendMidi = false;

        // Event list (preallocated, no allocation on the audio thread)
        union EventStorage
        {
            clap_event_header_t header;
            clap_event_note_t note;
            clap_event_midi_t midi;
            clap_event_param_value_t param;
            clap_event_note_expression_t expression;
        };
        // Note expressions waiting for the next note-on of their key (ADR-0105): pan, fine pitch, mod X, mod Y.
        struct PendingExpression { std::array<float, 4> value {}; std::uint8_t mask = 0; };
        std::array<PendingExpression, 128> pendingExpressions {};
        static constexpr std::uint32_t maxEvents = 512;
        std::array<EventStorage, maxEvents> events {};
        std::uint32_t eventCount = 0;
        clap_input_events_t inEvents {};
        clap_output_events_t outEvents {};

        // Requests that may arrive on any thread, serviced by a main-thread poller
        // (no allocation or locking on the calling thread).
        std::atomic<bool> callbackRequested { false };
        std::atomic<bool> latencyChanged { false };   // the plugin called clap_host_latency::changed
        std::atomic<std::uint64_t> pendingResize { 0 };  // (width << 32) | height, 0 = none
        std::unique_ptr<MainThreadPoller> poller;

        // Main-thread services
        std::map<clap_id, std::unique_ptr<PluginTimer>> timers;
        clap_id nextTimerId = 1;
        std::vector<int> registeredFds;
        Editor* editor = nullptr;

        JUCE_DECLARE_NON_COPYABLE (ClapPluginHost)
    };
}
