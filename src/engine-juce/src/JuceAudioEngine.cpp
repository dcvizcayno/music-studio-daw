#include "ms/engine/JuceAudioEngine.h"

namespace ms::engine
{
    JuceAudioEngine::JuceAudioEngine()
    {
        diskThread.startThread (juce::Thread::Priority::high);
        devices.addAudioCallback (&callback);
        devices.addMidiInputDeviceCallback ({}, &midiForwarder);  // all enabled MIDI inputs
    }

    JuceAudioEngine::~JuceAudioEngine()
    {
        devices.removeMidiInputDeviceCallback ({}, &midiForwarder);
        devices.removeAudioCallback (&callback);
        devices.closeAudioDevice();
        [[maybe_unused]] auto ignored = processor.setInstrument (nullptr);
        processor.stopRecording();
        processor.unloadFile();
        diskThread.stopThread (2000);
    }

    core::Result JuceAudioEngine::openDefaultDevice (int numInputChannels, int numOutputChannels)
    {
        const auto error = devices.initialiseWithDefaultDevices (numInputChannels, numOutputChannels);

        if (error.isNotEmpty())
            return core::Result::failure (error.toStdString());

        if (devices.getCurrentAudioDevice() == nullptr)
            return core::Result::failure ("No audio device could be opened.");

        return core::Result::success();
    }

    core::Result JuceAudioEngine::openSavedDevice (int numInputChannels, int numOutputChannels, const juce::XmlElement* saved)
    {
        if (saved == nullptr)
            return openDefaultDevice (numInputChannels, numOutputChannels);

        // The last argument falls back to the default device when the saved one is missing.
        const auto error = devices.initialise (numInputChannels, numOutputChannels, saved, true);
        if (error.isNotEmpty() || devices.getCurrentAudioDevice() == nullptr)
            return openDefaultDevice (numInputChannels, numOutputChannels);
        return core::Result::success();
    }

    int JuceAudioEngine::underrunCount() const
    {
        if (auto* device = devices.getCurrentAudioDevice())
            return device->getXRunCount();
        return -1;
    }

    void JuceAudioEngine::closeDevice()
    {
        devices.closeAudioDevice();
    }

    DeviceStatus JuceAudioEngine::deviceStatus() const
    {
        DeviceStatus status;
        auto* device = devices.getCurrentAudioDevice();

        if (device == nullptr || ! device->isOpen())
            return status;

        status.isOpen = true;
        status.typeName = device->getTypeName().toStdString();
        status.deviceName = device->getName().toStdString();
        status.sampleRate = device->getCurrentSampleRate();
        status.bufferSizeSamples = device->getCurrentBufferSizeSamples();
        status.activeInputChannels = device->getActiveInputChannels().countNumberOfSetBits();
        status.activeOutputChannels = device->getActiveOutputChannels().countNumberOfSetBits();
        status.reportedInputLatencySamples = device->getInputLatencyInSamples();
        status.reportedOutputLatencySamples = device->getOutputLatencyInSamples();
        const auto names = device->getInputChannelNames();
        const auto active = device->getActiveInputChannels();
        for (int i = 0; i < names.size(); ++i)
            if (active[i])
                status.inputNames.push_back (names[i].toStdString());
        return status;
    }

    core::Result JuceAudioEngine::loadInstrument (const std::filesystem::path& pluginFile)
    {
        const auto status = deviceStatus();
        std::string error;
        auto plugin = loadPluginFile (pluginFile, status.isOpen ? status.sampleRate : 48000.0,
                                      status.isOpen ? status.bufferSizeSamples : 512, error);

        if (plugin == nullptr)
            return core::Result::failure (error);

        return processor.setInstrument (std::move (plugin));
    }

    void JuceAudioEngine::unloadInstrument()
    {
        [[maybe_unused]] auto ignored = processor.setInstrument (nullptr);
    }

    std::optional<PluginInfo> JuceAudioEngine::instrumentInfo() const
    {
        if (auto* plugin = processor.instrument())
            return plugin->info();
        return std::nullopt;
    }

    void JuceAudioEngine::sendNote (int midiChannel, int noteNumber, float velocity, bool isNoteOn)
    {
        const auto channel = juce::jlimit (1, 16, midiChannel);
        const auto note = juce::jlimit (0, 127, noteNumber);
        processor.queueMidi (isNoteOn ? juce::MidiMessage::noteOn (channel, note, juce::jlimit (0.0f, 1.0f, velocity))
                                      : juce::MidiMessage::noteOff (channel, note, juce::jlimit (0.0f, 1.0f, velocity)));
    }

    std::unique_ptr<juce::Component> JuceAudioEngine::createInstrumentEditor()
    {
        if (auto* plugin = processor.instrument())
            return plugin->createEditor();
        return nullptr;
    }

    double JuceAudioEngine::cpuLoad() const
    {
        return devices.getCpuUsage();
    }

    void JuceAudioEngine::DeviceCallback::audioDeviceAboutToStart (juce::AudioIODevice* device)
    {
        processor.prepare (device->getCurrentSampleRate(),
                           device->getCurrentBufferSizeSamples(),
                           device->getActiveInputChannels().countNumberOfSetBits(),
                           device->getActiveOutputChannels().countNumberOfSetBits());
    }

    void JuceAudioEngine::DeviceCallback::audioDeviceStopped()
    {
        processor.release();
    }

    void JuceAudioEngine::DeviceCallback::audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                                                           float* const* outputs, int numOutputs,
                                                                           int numSamples,
                                                                           const juce::AudioIODeviceCallbackContext&)
    {
        processor.process (inputs, numInputs, outputs, numOutputs, numSamples);
    }
}
