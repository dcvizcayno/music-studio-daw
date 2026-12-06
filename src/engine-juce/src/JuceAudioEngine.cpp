#include "ms/engine/JuceAudioEngine.h"

namespace ms::engine
{
    JuceAudioEngine::JuceAudioEngine()
    {
        diskThread.startThread (juce::Thread::Priority::high);
        devices.addAudioCallback (&callback);
    }

    JuceAudioEngine::~JuceAudioEngine()
    {
        devices.removeAudioCallback (&callback);
        devices.closeAudioDevice();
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
        return status;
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
