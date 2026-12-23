#include "ms/engine/JuceAudioEngine.h"

#include <optional>

namespace ms::engine
{
    /** The UMP session, one input per MIDI 2.0 endpoint, and the decoder they share (ADR-0104). */
    struct JuceAudioEngine::Midi2 final : public juce::ump::Consumer
    {
        explicit Midi2 (JuceAudioEngine& e) : engine (e) {}
        ~Midi2() override
        {
            for (auto& in : inputs)
                in.removeConsumer (*this);
        }

        void consume (juce::ump::Iterator b, juce::ump::Iterator e, double) override
        {
            const std::scoped_lock lock (decodeLock);   // inputs may call from their own threads
            for (auto it = b; it != e; ++it)
            {
                const auto view = *it;
                decoder.feed (view.data(), view.size(),
                              [this] (const std::uint8_t* bytes, int size)
                              {
                                  engine.midiForwarder.handleIncomingMidiMessage (nullptr, juce::MidiMessage (bytes, size));
                              },
                              [this] (const model::NoteDetail& d)
                              {
                                  const std::scoped_lock detailLock (engine.detailLock);
                                  if (engine.noteDetails.size() < 100000)
                                      engine.noteDetails.push_back (d);
                              });
            }
        }

        JuceAudioEngine& engine;
        std::mutex decodeLock;
        UmpDecoder decoder;
        std::optional<juce::ump::Session> session;
        std::vector<juce::ump::Input> inputs;
    };

    juce::StringArray JuceAudioEngine::midi2Endpoints()
    {
        juce::StringArray names;
        auto* endpoints = juce::ump::Endpoints::getInstance();
        if (endpoints == nullptr)
            return names;
        for (const auto& id : endpoints->getEndpoints())
            if (const auto ep = endpoints->getEndpoint (id); ep && ep->hasMidi2Support())
                names.add (ep->getName());
        return names;
    }

    juce::StringArray JuceAudioEngine::setMidi2Input (bool on)
    {
        midi2.reset();
        for (const auto& id : midi1TurnedOff)   // give back the MIDI 1.0 ports turned off for MIDI 2.0
            devices.setMidiInputDeviceEnabled (id, true);
        midi1TurnedOff.clear();
        juce::StringArray opened;
        if (! on)
            return opened;
        auto* endpoints = juce::ump::Endpoints::getInstance();
        if (endpoints == nullptr)
            return opened;
        auto next = std::make_unique<Midi2> (*this);
        next->session.emplace (endpoints->makeSession ("Music Studio"));
        for (const auto& id : endpoints->getEndpoints())
        {
            const auto ep = endpoints->getEndpoint (id);
            if (! ep || ! ep->hasMidi2Support())
                continue;
            auto input = next->session->connectInput (id, juce::ump::PacketProtocol::MIDI_2_0);
            if (! input.isAlive())
                continue;
            input.addConsumer (*next);
            next->inputs.push_back (std::move (input));
            opened.add (ep->getName());
            // The same keyboard's MIDI 1.0 port would deliver every note a second time.
            for (const auto& info : juce::MidiInput::getAvailableDevices())
                if ((info.name.containsIgnoreCase (ep->getName()) || ep->getName().containsIgnoreCase (info.name))
                    && devices.isMidiInputDeviceEnabled (info.identifier))
                {
                    devices.setMidiInputDeviceEnabled (info.identifier, false);
                    midi1TurnedOff.add (info.identifier);
                }
        }
        if (! next->inputs.empty())
            midi2 = std::move (next);
        return opened;
    }

    void JuceAudioEngine::drainNoteDetails (std::vector<model::NoteDetail>& out)
    {
        const std::scoped_lock lock (detailLock);
        out.insert (out.end(), noteDetails.begin(), noteDetails.end());
        noteDetails.clear();
    }

    JuceAudioEngine::JuceAudioEngine()
    {
        diskThread.startThread (juce::Thread::Priority::high);
        devices.addAudioCallback (&callback);
        devices.addMidiInputDeviceCallback ({}, &midiForwarder);  // all enabled MIDI inputs
    }

    JuceAudioEngine::~JuceAudioEngine()
    {
        midi2.reset();   // stop MIDI 2.0 input before the forwarder it feeds goes away
        devices.removeMidiInputDeviceCallback ({}, &midiForwarder);
        devices.removeAudioCallback (&callback);
        devices.closeAudioDevice();
        [[maybe_unused]] auto ignored = processor.setInstrument (nullptr);
        processor.stopRecording();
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

    JuceAudioEngine::CallbackReport JuceAudioEngine::callbackReport() const
    {
        return { callback.stats.read(),
                 processor.clippedBuffers() - callback.clippedAtReset.load (std::memory_order_relaxed) };
    }

    void JuceAudioEngine::resetCallbackReport() noexcept
    {
        callback.clippedAtReset.store (processor.clippedBuffers(), std::memory_order_relaxed);
        callback.stats.requestReset();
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
        stats.prepare (device->getCurrentSampleRate());
        clippedAtReset.store (processor.clippedBuffers(), std::memory_order_relaxed);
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
        stats.begin (juce::Time::getMillisecondCounterHiRes());
        processor.process (inputs, numInputs, outputs, numOutputs, numSamples);
        stats.end (juce::Time::getMillisecondCounterHiRes(), numSamples);
    }
}
