#pragma once

#include <ms/core/CallbackStats.h>
#include <ms/engine/AudioEngine.h>
#include <ms/engine/EngineProcessor.h>
#include <ms/engine/MidiMonitor.h>
#include <ms/engine/UmpDecoder.h>

#include <memory>
#include <mutex>
#include <vector>

#include <juce_audio_devices/juce_audio_devices.h>

namespace ms::engine
{
    /** ms::engine::AudioEngine backed by juce::AudioDeviceManager.

        Supported device types come from JUCE: WASAPI, DirectSound and (when the build has the
        Steinberg ASIO SDK, ADR-0057) ASIO on Windows, CoreAudio on macOS, ALSA and JACK on Linux. */
    class JuceAudioEngine final : public AudioEngine
    {
    public:
        JuceAudioEngine();
        ~JuceAudioEngine() override;

        /** For the device settings UI only. Product code should use the AudioEngine interface. */
        [[nodiscard]] juce::AudioDeviceManager& deviceManager() noexcept { return devices; }

        /** The song player. Message-thread API; see ProjectPlayer for threading rules. */
        [[nodiscard]] ProjectPlayer& projectPlayer() noexcept { return processor.projectPlayer(); }
        [[nodiscard]] EngineProcessor& engineProcessor() noexcept { return processor; }
        [[nodiscard]] const EngineProcessor& engineProcessor() const noexcept { return processor; }
        [[nodiscard]] double recordingStartBeat() const noexcept { return processor.recordingStartBeat(); }
        /** Plays a MIDI message as if it came from an input device (musical typing). */
        bool queueMidi (const juce::MidiMessage& m) noexcept { return processor.queueMidi (m); }

        core::Result openDefaultDevice (int numInputChannels, int numOutputChannels) override;
        /** Opens the device described by `saved` (from AudioDeviceManager::createStateXml), or the
            default device when it is null or that device is gone. */
        core::Result openSavedDevice (int numInputChannels, int numOutputChannels, const juce::XmlElement* saved);

        /** MIDI from input devices reaches instruments only while this is on (the Setup
            window's "Play instruments from MIDI inputs"). The monitor sees everything. */
        void setMidiInputPlays (bool on) noexcept                               { midiForwarder.plays.store (on); }
        [[nodiscard]] bool midiInputPlays() const noexcept                      { return midiForwarder.plays.load(); }
        /** Ports turned off because their keyboard plays through MIDI 2.0 instead. */
        [[nodiscard]] const juce::StringArray& midi1PortsReplaced() const noexcept { return midi1TurnedOff; }
        [[nodiscard]] const MidiMonitor& midiMonitor() const noexcept           { return midiForwarder.monitor; }

        /** MIDI 2.0 input (ADR-0104). On: every endpoint that speaks MIDI 2.0 is opened through
            JUCE's UMP session in the MIDI 2.0 protocol, and the MIDI 1.0 input of the same name is
            turned off so notes do not arrive twice. Messages then play and record as before, and
            each finished note's MIDI 2.0 detail waits for drainNoteDetails(). Message thread.
            Returns the names of the endpoints opened. */
        juce::StringArray setMidi2Input (bool on);
        [[nodiscard]] bool midi2InputOn() const noexcept                        { return midi2 != nullptr; }
        /** The MIDI 2.0 endpoints this system lists now (empty where the OS offers none). */
        [[nodiscard]] static juce::StringArray midi2Endpoints();
        /** Moves the note details gathered since the last call into `out` (any thread). */
        void drainNoteDetails (std::vector<model::NoteDetail>& out);

        /** Buffer underruns the driver reported since the device opened, or -1 when it does
            not count them. */
        [[nodiscard]] int underrunCount() const;
        /** How long each audio callback took and how late the driver started it (ADR-0214). Starts
            again when a device opens, its settings change or resetCallbackReport() is called. */
        struct CallbackReport
        {
            core::CallbackStats::Reading timing;
            std::uint32_t clippedBuffers = 0;   ///< went over 0 dBFS
        };
        [[nodiscard]] CallbackReport callbackReport() const;
        void resetCallbackReport() noexcept;
        void closeDevice() override;
        [[nodiscard]] DeviceStatus deviceStatus() const override;

        core::Result startRecording (const std::filesystem::path& file, int firstInput, int numChannels) override
        {
            return processor.startRecording (file, firstInput, numChannels);
        }
        void stopRecording() override                                           { processor.stopRecording(); }
        [[nodiscard]] bool isRecording() const override                         { return processor.isRecording(); }

        void setInputMonitoring (bool on) override                              { processor.setInputMonitoring (on); }
        [[nodiscard]] bool isInputMonitoring() const override                   { return processor.isInputMonitoring(); }

        void startRoundTripMeasurement() override                               { processor.startRoundTripMeasurement(); }
        [[nodiscard]] RoundTripState roundTripState() const override            { return processor.roundTripState(); }
        [[nodiscard]] double lastRoundTripMilliseconds() const override         { return processor.lastRoundTripMilliseconds(); }

        core::Result loadInstrument (const std::filesystem::path& pluginFile) override;
        void unloadInstrument() override;
        [[nodiscard]] std::optional<PluginInfo> instrumentInfo() const override;
        void sendNote (int midiChannel, int noteNumber, float velocity, bool isNoteOn) override;

        /** For the UI: the instrument's editor, or nullptr. Destroy it before unloading
            or replacing the instrument. */
        [[nodiscard]] std::unique_ptr<juce::Component> createInstrumentEditor();

        /** MIDI arriving from enabled MIDI input devices is forwarded to the instrument. */
        [[nodiscard]] LevelReading inputPeak() override                         { return processor.takeInputPeak(); }
        [[nodiscard]] LevelReading outputPeak() override                        { return processor.takeOutputPeak(); }
        [[nodiscard]] double cpuLoad() const override;
        [[nodiscard]] std::uint32_t outputGuardTrips() const override           { return processor.outputGuardTrips(); }

    private:
        class DeviceCallback final : public juce::AudioIODeviceCallback
        {
        public:
            explicit DeviceCallback (EngineProcessor& p) : processor (p) {}

            void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
            void audioDeviceStopped() override;
            void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                                   float* const* outputs, int numOutputs,
                                                   int numSamples,
                                                   const juce::AudioIODeviceCallbackContext&) override;
        private:
            EngineProcessor& processor;

        public:
            core::CallbackStats stats;
            std::atomic<std::uint32_t> clippedAtReset { 0 };
        };

        class MidiInputForwarder final : public juce::MidiInputCallback
        {
        public:
            explicit MidiInputForwarder (EngineProcessor& p) : processor (p) {}
            void handleIncomingMidiMessage (juce::MidiInput* source, const juce::MidiMessage& message) override
            {
                const bool play = plays.load (std::memory_order_relaxed);
                if (play)
                    processor.queueMidi (message);
                // Active sensing (0xFE) arrives several times a second from many keyboards: it
                // would flood the monitor and keep the light on, and it carries nothing to play.
                if (! message.isActiveSense())
                    monitor.push (source != nullptr ? source->getName() : juce::String(), message, play);
            }
            std::atomic<bool> plays { true };
            MidiMonitor monitor;
        private:
            EngineProcessor& processor;
        };

        struct Midi2;   // the UMP session and its inputs (JuceAudioEngine.cpp)
        std::unique_ptr<Midi2> midi2;
        juce::StringArray midi1TurnedOff;
        std::mutex detailLock;
        std::vector<model::NoteDetail> noteDetails;

        juce::TimeSliceThread diskThread { "Music Studio disk I/O" };
        juce::AudioDeviceManager devices;
        EngineProcessor processor { diskThread };
        DeviceCallback callback { processor };
        MidiInputForwarder midiForwarder { processor };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (JuceAudioEngine)
    };
}
