#include "JucePluginHost.h"
#include "PluginTransport.h"

#include <algorithm>
#include <cmath>

namespace ms::engine
{
    namespace
    {
        constexpr int midiScratchBytes = 8192;

        /** One format manager for the process lifetime, used on the message thread only. */
        juce::AudioPluginFormatManager& formatManager()
        {
            static const auto manager = []
            {
                auto m = std::make_unique<juce::AudioPluginFormatManager>();
                juce::addDefaultFormatsToManager (*m);
                return m;
            }();
            return *manager;
        }

        bool isInstrumentDescription (const juce::PluginDescription& d)
        {
            return d.isInstrument;
        }
    }

    std::unique_ptr<JucePluginHost> JucePluginHost::load (const juce::File& file, double sampleRate, int blockSize, std::string& error,
                                                          PluginRole prefer)
    {
        auto& formats = formatManager();
        const auto path = file.getFullPathName();

        for (auto* format : formats.getFormats())
        {
            if (! format->fileMightContainThisPluginType (path))
                continue;

            juce::OwnedArray<juce::PluginDescription> found;
            format->findAllTypesForFile (found, path);

            if (found.isEmpty())
                continue;

            // Prefer the role asked for (an instrument for the rack, an effect for a mixer
            // slot); otherwise take the first plugin in the file.
            const bool wantInstrument = prefer == PluginRole::instrument;
            auto* chosen = found.getFirst();
            for (auto* d : found)
                if (isInstrumentDescription (*d) == wantInstrument) { chosen = d; break; }

            juce::String message;
            auto instance = formats.createPluginInstance (*chosen, sampleRate > 0.0 ? sampleRate : 48000.0,
                                                          blockSize > 0 ? blockSize : 512, message);

            if (instance == nullptr)
            {
                error = "Could not open " + chosen->name.toStdString() + ": " + message.toStdString();
                return nullptr;
            }

            return std::unique_ptr<JucePluginHost> (new JucePluginHost (std::move (instance), format->getName()));
        }

        error = "No VST3, AudioUnit or LV2 plugin found in " + path.toStdString();
        return nullptr;
    }

    JucePluginHost::JucePluginHost (std::unique_ptr<juce::AudioPluginInstance> p, juce::String format)
        : instance (std::move (p)), formatName (std::move (format))
    {
        instance->setPlayHead (&playHead);   // tempo, position and play state (audit H2)
        instance->addListener (this);         // latency changes (audit H5)
        for (auto* param : instance->getParameters())
            if (param != nullptr && param->isAutomatable())
                automatable.push_back (param);
    }

    JucePluginHost::~JucePluginHost()
    {
        release();
        instance->setPlayHead (nullptr);
        instance->removeListener (this);
        // Any editor must already have been destroyed by its owner (see HostedPlugin).
        jassert (instance->getActiveEditor() == nullptr);
    }

    PluginInfo JucePluginHost::info() const
    {
        const auto d = instance->getPluginDescription();
        PluginInfo i;
        i.name = d.name.toStdString();
        i.vendor = d.manufacturerName.toStdString();
        i.version = d.version.toStdString();
        i.format = formatName.toStdString();
        i.stableId = (formatName.toLowerCase() + ":" + d.createIdentifierString()).toStdString();
        i.category = d.category.toStdString();
        i.isInstrument = d.isInstrument;
        i.hasEditor = instance->hasEditor();
        i.latencySamples = instance->getLatencySamples();
        i.hasSidechainInput = instance->getBusCount (true) > 1;
        return i;
    }

    bool JucePluginHost::prepare (double sampleRate, int maximumBlockSize, std::string& error)
    {
        release();

        // Ask for stereo main buses where the plugin allows it; keep its own layout otherwise.
        auto layout = instance->getBusesLayout();
        if (layout.outputBuses.size() > 0)
            layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        if (layout.inputBuses.size() > 0)
            layout.inputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        if (instance->checkBusesLayoutSupported (layout))
            instance->setBusesLayout (layout);
        // A second input bus is the key (sidechain): stereo if it takes it, else what it has (audit H6).
        if (layout.inputBuses.size() > 1)
        {
            auto keyed = instance->getBusesLayout();
            keyed.inputBuses.getReference (1) = juce::AudioChannelSet::stereo();
            if (instance->checkBusesLayoutSupported (keyed))
                instance->setBusesLayout (keyed);
        }

        instance->enableAllBuses();
        sidechainChannels = { -1, -1 };
        if (auto* key = instance->getBus (true, 1); key != nullptr && key->isEnabled())
            for (int ch = 0; ch < std::min (2, key->getNumberOfChannels()); ++ch)
                sidechainChannels[static_cast<size_t> (ch)] = key->getChannelIndexInProcessBlockBuffer (ch);
        instance->setRateAndBufferSizeDetails (sampleRate, maximumBlockSize);
        instance->prepareToPlay (sampleRate, maximumBlockSize);

        const auto channels = std::max ({ instance->getTotalNumInputChannels(), instance->getTotalNumOutputChannels(), 2 });
        buffer.setSize (channels, maximumBlockSize);
        midiScratch.ensureSize (midiScratchBytes);

        if (instance->getTotalNumOutputChannels() == 0)
        {
            error = "This plugin has no audio outputs.";
            instance->releaseResources();
            return false;
        }

        prepared = true;
        return true;
    }

    void JucePluginHost::release()
    {
        if (prepared)
            instance->releaseResources();
        prepared = false;
    }

    void JucePluginHost::process (float* const* channels, int numChannels, int numSamples, const juce::MidiBuffer& midi) noexcept
    {
        if (! prepared || numSamples > buffer.getNumSamples())
            return;

        // Wrap the preallocated buffer at this block's length (no allocation).
        juce::AudioBuffer<float> block (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), numSamples);

        const auto ins = instance->getTotalNumInputChannels();
        for (int ch = 0; ch < block.getNumChannels(); ++ch)
        {
            if (ch < ins && ch < numChannels)
                block.copyFrom (ch, 0, channels[ch], numSamples);
            else
                block.clear (ch, 0, numSamples);
        }
        // The key goes over whatever the main input wrote into those channels.
        if (sidechainLeft != nullptr)
        {
            const auto mono = sidechainChannels[1] < 0;
            for (size_t k = 0; k < 2; ++k)
                if (const auto ch = sidechainChannels[k]; ch >= 0 && ch < block.getNumChannels() && ch < ins)
                {
                    if (mono)
                    {
                        block.copyFrom (ch, 0, sidechainLeft, numSamples, 0.5f);
                        block.addFrom (ch, 0, sidechainRight, numSamples, 0.5f);
                    }
                    else
                        block.copyFrom (ch, 0, k == 0 ? sidechainLeft : sidechainRight, numSamples);
                }
        }
        sidechainLeft = sidechainRight = nullptr;   // one block only

        midiScratch.clear();
        midiScratch.addEvents (midi, 0, numSamples, 0);

        instance->processBlock (block, midiScratch);

        const auto outs = instance->getTotalNumOutputChannels();
        constexpr float ceiling = 16.0f;   // +24 dBFS: preserves float headroom while blocking NaN/Inf blow-ups
        for (int ch = 0; ch < numChannels; ++ch)
        {
            const auto* src = block.getReadPointer (std::min (ch, outs - 1));
            auto* dst = channels[ch];
            for (int i = 0; i < numSamples; ++i)
            {
                const auto s = src[i];
                dst[i] = std::isfinite (s) ? std::clamp (s, -ceiling, ceiling) : 0.0f;
            }
        }
    }

    juce::Optional<juce::AudioPlayHead::PositionInfo> JucePluginHost::PlayHead::getPosition() const
    {
        return transport::toJuce (transport);
    }

    std::vector<PluginParameter> JucePluginHost::parameters()
    {
        std::vector<PluginParameter> list;
        for (auto* param : automatable)
        {
            PluginParameter info;
            if (auto* hosted = dynamic_cast<juce::HostedAudioProcessorParameter*> (param))
                info.id = hosted->getParameterID().toStdString();
            if (info.id.empty())
                info.id = "#" + std::to_string (param->getParameterIndex());
            info.name = param->getName (64).toStdString();
            info.defaultValue = param->getDefaultValue();
            const auto steps = param->getNumSteps();
            info.steps = param->isDiscrete() && steps > 1 && steps < 0x7fffffff ? steps : 0;
            list.push_back (std::move (info));
        }
        return list;
    }

    float JucePluginHost::parameterValue (int index)
    {
        return index >= 0 && index < static_cast<int> (automatable.size()) ? automatable[static_cast<size_t> (index)]->getValue() : 0.0f;
    }

    void JucePluginHost::setParameter (int index, float normalized) noexcept
    {
        if (index >= 0 && index < static_cast<int> (automatable.size()))
            automatable[static_cast<size_t> (index)]->setValue (std::clamp (normalized, 0.0f, 1.0f));
    }

    std::unique_ptr<juce::Component> JucePluginHost::createEditor()
    {
        if (! instance->hasEditor())
            return nullptr;
        return std::unique_ptr<juce::Component> (instance->createEditorAndMakeActive());
    }

    bool JucePluginHost::saveState (std::vector<std::uint8_t>& out)
    {
        juce::MemoryBlock block;
        instance->getStateInformation (block);
        if (block.getSize() > maxStateBytes)
        {
            out.clear();
            return false;
        }
        const auto* p = static_cast<const std::uint8_t*> (block.getData());
        out.assign (p, p + block.getSize());
        return true;
    }

    bool JucePluginHost::loadState (const std::vector<std::uint8_t>& data)
    {
        if (data.empty() || data.size() > maxStateBytes)
            return false;
        instance->setStateInformation (data.data(), static_cast<int> (data.size()));
        return true;
    }
}
