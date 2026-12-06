// Minimal VST3 instrument used only by the host tests. Not shipped.
// Same behaviour as the CLAP fixture: monophonic 0.5 amplitude sine, note off -> silence.

#include <juce_audio_processors/juce_audio_processors.h>

class Vst3TestSynth final : public juce::AudioProcessor
{
public:
    Vst3TestSynth()
        : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
    {
    }

    const juce::String getName() const override { return "MS Test Sine VST3"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    bool hasEditor() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

    void prepareToPlay (double sr, int) override { sampleRate = sr; phase = 0.0; amplitude = 0.0f; }
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override
    {
        auto it = midi.begin();
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            while (it != midi.end() && (*it).samplePosition <= i)
            {
                const auto m = (*it).getMessage();
                if (m.isNoteOn()) { key = m.getNoteNumber(); frequency = juce::MidiMessage::getMidiNoteInHertz (key); amplitude = 0.5f; }
                else if (m.isNoteOff() && m.getNoteNumber() == key) { amplitude = 0.0f; key = -1; }
                ++it;
            }

            float value = 0.0f;
            if (amplitude > 0.0f)
            {
                value = amplitude * static_cast<float> (std::sin (phase));
                phase += juce::MathConstants<double>::twoPi * frequency / sampleRate;
                if (phase > juce::MathConstants<double>::twoPi)
                    phase -= juce::MathConstants<double>::twoPi;
            }

            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                buffer.setSample (ch, i, value);
        }
    }

private:
    double sampleRate = 48000.0, phase = 0.0, frequency = 440.0;
    float amplitude = 0.0f;
    int key = -1;
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Vst3TestSynth(); }
