#pragma once

#include <ms/core/Result.h>
#include <ms/core/RoundTripDetector.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ms::engine
{
    struct DeviceStatus
    {
        bool isOpen = false;
        std::string typeName;            ///< e.g. "Windows Audio", "CoreAudio", "ALSA", "JACK"
        std::string deviceName;
        double sampleRate = 0.0;
        int bufferSizeSamples = 0;
        int activeInputChannels = 0;
        int activeOutputChannels = 0;
        int reportedInputLatencySamples = 0;   ///< As reported by the driver; may be inaccurate.
        int reportedOutputLatencySamples = 0;
        std::vector<std::string> inputNames;   ///< the active inputs, in the order the engine sees them
    };

    /** Peak levels in linear gain (0 to 1+). Decays on read side are a UI concern. */
    struct LevelReading
    {
        float left = 0.0f;
        float right = 0.0f;
    };

    using RoundTripState = core::RoundTripDetector::State;

    /** What the user needs to know about a loaded plugin. */
    struct PluginInfo
    {
        std::string name;
        std::string vendor;
        std::string version;
        std::string format;           ///< "VST3", "CLAP", "AudioUnit", "LV2"
        bool isInstrument = false;
        bool hasEditor = false;
        int latencySamples = 0;
        bool hasSidechainInput = false;   ///< an effect with a second (key) audio input
    };

    /** Phase 0 engine surface: device, single-file playback, input recording, latency.

        This interface will grow (tracks, graph, plugins) but must stay free of any
        framework types so the engine implementation can be replaced (ADR-0002).
        All methods are called from the message/UI thread unless stated otherwise. */
    class AudioEngine
    {
    public:
        virtual ~AudioEngine() = default;

        // Device
        virtual core::Result openDefaultDevice (int numInputChannels, int numOutputChannels) = 0;
        virtual void closeDevice() = 0;
        [[nodiscard]] virtual DeviceStatus deviceStatus() const = 0;

        // Playback of one audio file (spike scope)
        virtual core::Result loadPlaybackFile (const std::filesystem::path& file) = 0;
        virtual void unloadPlaybackFile() = 0;
        virtual void play() = 0;
        virtual void stop() = 0;
        virtual void setPositionSeconds (double seconds) = 0;
        [[nodiscard]] virtual double positionSeconds() const = 0;
        [[nodiscard]] virtual double lengthSeconds() const = 0;
        [[nodiscard]] virtual bool isPlaying() const = 0;

        // Recording the device input to a WAV file
        /** Records `numChannels` (1 or 2) active inputs starting at input `firstInput` (0-based). */
        virtual core::Result startRecording (const std::filesystem::path& file, int firstInput, int numChannels) = 0;
        virtual void stopRecording() = 0;
        [[nodiscard]] virtual bool isRecording() const = 0;

        /** When on, the input is mixed into the output (software monitoring). Off by default
            to avoid feedback when using speakers and a microphone. */
        virtual void setInputMonitoring (bool shouldMonitor) = 0;
        [[nodiscard]] virtual bool isInputMonitoring() const = 0;

        // Latency measurement (needs a loopback cable from output 1 to input 1)
        virtual void startRoundTripMeasurement() = 0;
        [[nodiscard]] virtual RoundTripState roundTripState() const = 0;
        [[nodiscard]] virtual double lastRoundTripMilliseconds() const = 0;

        // Instrument slot (spike 2): one plugin instrument mixed into the output.
        /** Loads a VST3, CLAP, AU (macOS) or LV2 plugin file and makes it the active
            instrument, replacing any previous one without stopping audio. */
        virtual core::Result loadInstrument (const std::filesystem::path& pluginFile) = 0;
        virtual void unloadInstrument() = 0;
        [[nodiscard]] virtual std::optional<PluginInfo> instrumentInfo() const = 0;

        /** Queues a note for the instrument. Safe from any non-audio thread. */
        virtual void sendNote (int midiChannel, int noteNumber, float velocity, bool isNoteOn) = 0;

        // Metering (safe to poll from a UI timer)
        [[nodiscard]] virtual LevelReading inputPeak() = 0;   ///< Returns and resets the held peak.
        [[nodiscard]] virtual LevelReading outputPeak() = 0;  ///< Returns and resets the held peak.
        [[nodiscard]] virtual double cpuLoad() const = 0;     ///< 0 to 1, audio callback load.
    };
}
