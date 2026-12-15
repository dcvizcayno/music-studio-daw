#pragma once

#include <ms/engine/HostedPlugin.h>

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ms::engine
{
    /** Invoked once when an out-of-process sandbox worker crashes, disconnects, or exceeds
        the real-time block watchdog timeout. Callers can use this to record quarantine. */
    using SandboxCrashCallback = std::function<void (const std::string& reason)>;

    /** Out-of-process plugin host bridge (P2-5, ADR-0179).
        Runs a third-party VST3/CLAP/AU/LV2 plugin inside an isolated child worker process
        connected over a cross-platform juce::NamedPipe length-prefixed binary protocol.
        If the worker crashes or hangs beyond the bounded block watchdog timeout, process()
        atomically latches crashed = true, terminates the worker, outputs clean silence without
        crashing the host DAW, and invokes onCrash once. */
    class SandboxedHostedPlugin final : public HostedPlugin
    {
    public:
        static constexpr int defaultBlockWatchdogMs = 500;
        static constexpr int defaultControlTimeoutMs = 5000;
        static constexpr int defaultInitTimeoutMs = 15000;

        ~SandboxedHostedPlugin() override;

        [[nodiscard]] PluginInfo info() const override;
        bool prepare (double sampleRate, int maximumBlockSize, std::string& error) override;
        void release() override;
        void process (float* const* channels, int numChannels, int numSamples,
                      const juce::MidiBuffer& midi) noexcept override;
        bool takeLatencyChanged() noexcept override;
        void setTransport (const HostTransport& transport) noexcept override;
        void setSidechain (const float* left, const float* right) noexcept override;
        [[nodiscard]] std::unique_ptr<juce::Component> createEditor() override;
        bool saveState (std::vector<std::uint8_t>& out) override;
        bool loadState (const std::vector<std::uint8_t>& data) override;
        [[nodiscard]] std::vector<PluginParameter> parameters() override;
        [[nodiscard]] float parameterValue (int index) override;
        void setParameter (int index, float normalized) noexcept override;
        [[nodiscard]] bool takesNoteExpressions() const noexcept override;

        /** True once the worker process crashed, disconnected unexpectedly, or exceeded the
            bounded block watchdog timeout. Safe to call from any thread. */
        [[nodiscard]] bool hasCrashed() const noexcept { return crashed.load (std::memory_order_acquire); }

        /** Duration of the last completed process() RPC in microseconds (>= 0). Safe from any thread. */
        [[nodiscard]] std::int64_t lastProcessCpuMicros() const noexcept { return lastProcessMicros.load (std::memory_order_relaxed); }

        /** Diagnostic reason captured when hasCrashed() latched true (empty if healthy). */
        [[nodiscard]] std::string crashReason() const;

        /** True while the backing worker child process is still alive. */
        [[nodiscard]] bool isWorkerRunning() const noexcept;

        /** Configures the bounded per-block watchdog timeout in milliseconds (minimum 20 ms). */
        void setWatchdogTimeoutMs (int timeoutMs) noexcept;

        /** Loads a plugin file inside an isolated worker process spawned from `helperExe`.
            Returns nullptr and populates `error` on launch, IPC, or plugin load failure.
            If `helperLaunchFailedOut` is non-null, sets it to true when the helper executable
            itself was missing or failed to launch (allowing callers to distinguish fallback vs
            plugin-side load failure). */
        [[nodiscard]] static std::unique_ptr<SandboxedHostedPlugin> load (
            const juce::File& helperExe,
            const std::filesystem::path& file,
            double sampleRate,
            int blockSize,
            std::string& error,
            PluginRole prefer = PluginRole::instrument,
            SandboxCrashCallback onCrash = {},
            const juce::StringArray& extraWorkerArgs = {},
            int blockWatchdogMs = defaultBlockWatchdogMs,
            bool* helperLaunchFailedOut = nullptr);

    private:
        SandboxedHostedPlugin() = default;

        void handleWorkerFault (const char* reason) noexcept;
        void shutdownWorker() noexcept;

        std::unique_ptr<juce::ChildProcess> child;
        std::unique_ptr<juce::NamedPipe> pipe;
        mutable std::mutex ipcMutex;
        mutable std::mutex faultMutex;

        PluginInfo cachedInfo;
        std::vector<PluginParameter> cachedParams;
        std::atomic<bool> noteExpressions { false };
        std::atomic<bool> sidechainSupported { false };

        // Wait-free parameter staging from any thread to the next process() block.
        std::unique_ptr<std::atomic<float>[]> stagedParamValues;
        std::unique_ptr<std::atomic<std::uint8_t>[]> stagedParamDirty;
        size_t stagedParamCount = 0;

        // Audio-thread per-block staging (setTransport / setSidechain called immediately before process).
        HostTransport pendingTransport;
        bool hasPendingTransport = false;
        const float* pendingSidechainL = nullptr;
        const float* pendingSidechainR = nullptr;

        // Pre-allocated IPC serialization buffers (reserved in prepare() for RT safety).
        std::vector<std::uint8_t> txPayload;
        std::vector<std::uint8_t> txWire;
        std::vector<std::uint8_t> rxPayload;

        std::atomic<bool> prepared { false };
        std::atomic<bool> crashed { false };
        std::atomic<int> reportedLatency { 0 };
        std::atomic<bool> latencyChangedFlag { false };
        std::atomic<std::int64_t> lastProcessMicros { 0 };
        std::atomic<int> blockWatchdogMs { defaultBlockWatchdogMs };

        std::string faultReason;
        SandboxCrashCallback onCrashCallback;
    };

    /** Convenience free function matching loadPluginFile() to launch and host a plugin inside
        an out-of-process sandbox worker (P2-5, ADR-0179). */
    [[nodiscard]] std::unique_ptr<SandboxedHostedPlugin> loadPluginFileSandboxed (
        const juce::File& helperExe,
        const std::filesystem::path& file,
        double sampleRate,
        int blockSize,
        std::string& error,
        PluginRole prefer = PluginRole::instrument,
        SandboxCrashCallback onCrash = {},
        const juce::StringArray& extraWorkerArgs = {},
        int blockWatchdogMs = SandboxedHostedPlugin::defaultBlockWatchdogMs,
        bool* helperLaunchFailedOut = nullptr);

    /** Entry point executed by `--plugin-host-worker <pipe> --plugin-file <path> [--role effect|instrument]`
        child processes. Connects to `pipeName`, loads `pluginFile`, serves IPC audio/MIDI/param/state
        requests until Shutdown or host disconnect, and returns 0 on clean shutdown.
        `crashAfterBlocks > 0` and `hangOnProcess = true` provide deterministic fault injection for tests. */
    int runPluginHostWorker (const juce::String& pipeName,
                             const juce::File& pluginFile,
                             PluginRole prefer,
                             int crashAfterBlocks = 0,
                             bool hangOnProcess = false);
}
