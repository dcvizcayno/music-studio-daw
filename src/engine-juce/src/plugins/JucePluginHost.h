#pragma once

#include <ms/engine/HostedPlugin.h>

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <atomic>

namespace ms::engine
{
    /** Hosts VST3, AudioUnit (macOS) and LV2 plugins through JUCE's plugin formats. */
    class JucePluginHost final : public HostedPlugin, private juce::AudioProcessorListener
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
        void setTransport (const HostTransport& transport) noexcept override { playHead.transport = transport; }
        void setSidechain (const float* left, const float* right) noexcept override
        {
            sidechainLeft = left;
            sidechainRight = right != nullptr ? right : left;
        }
        bool takeLatencyChanged() noexcept override { return latencyChanged.exchange (false); }

    private:
        /** Answers the plugin's getPlayHead() with the transport set for this block (audio thread). */
        struct PlayHead final : juce::AudioPlayHead
        {
            HostTransport transport;
            juce::Optional<PositionInfo> getPosition() const override;
        };

        JucePluginHost (std::unique_ptr<juce::AudioPluginInstance>, juce::String formatName);

        PlayHead playHead;   // declared before the instance, so it outlives it
        std::unique_ptr<juce::AudioPluginInstance> instance;
        juce::String formatName;
        juce::AudioBuffer<float> buffer;  // max(in, out) channels, preallocated in prepare()
        juce::MidiBuffer midiScratch;
        bool prepared = false;
        const float* sidechainLeft = nullptr;   // audio thread: set before each process()
        const float* sidechainRight = nullptr;
        std::array<int, 2> sidechainChannels { -1, -1 };   // buffer channels of input bus 1, -1 = none
        std::atomic<bool> latencyChanged { false };   // set from any thread by audioProcessorChanged()

        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& details) override
        {
            if (details.latencyChanged)
                latencyChanged.store (true);
        }
        std::vector<juce::AudioProcessorParameter*> automatable;   // fixed at load, in order
    };
}
