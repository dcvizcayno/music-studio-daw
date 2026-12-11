#pragma once

#include <ms/engine/HostedPlugin.h>

#include <juce_audio_processors/juce_audio_processors.h>

namespace ms::engine
{
    /** Hosts VST3, AudioUnit (macOS) and LV2 plugins through JUCE's plugin formats. */
    class JucePluginHost final : public HostedPlugin
    {
    public:
        static std::unique_ptr<JucePluginHost> load (const juce::File& file, double sampleRate, int blockSize, std::string& error,
                                                     PluginRole prefer = PluginRole::instrument);

        ~JucePluginHost() override;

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

    private:
        JucePluginHost (std::unique_ptr<juce::AudioPluginInstance>, juce::String formatName);

        std::unique_ptr<juce::AudioPluginInstance> instance;
        juce::String formatName;
        juce::AudioBuffer<float> buffer;  // max(in, out) channels, preallocated in prepare()
        juce::MidiBuffer midiScratch;
        bool prepared = false;
        std::vector<juce::AudioProcessorParameter*> automatable;   // fixed at load, in order
    };
}
