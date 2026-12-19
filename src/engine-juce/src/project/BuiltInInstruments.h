#pragma once

#include <ms/dsp/MrInstrumentEngine.h>
#include <ms/model/Project.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <memory>

namespace ms::engine
{
    /** Instruments that ship with the app, synthesised in code (no sample licensing).
        All methods except prepare() are real-time safe. */
    class BuiltInInstrument
    {
    public:
        virtual ~BuiltInInstrument() = default;
        virtual void prepare (double sampleRate) = 0;
        /** Adds into left/right. Events are MIDI note on/off at sample offsets. */
        virtual void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept = 0;
        virtual void allNotesOff() noexcept = 0;
        /** Studio Synth only (ADR-0081): a new sound, from any thread; playing notes carry on. */
        virtual void setSynthPatch (const model::synth::Patch&) {}
        /** Modeled Plucked Strings (F14, ADR-0165): live parameter update from any thread. */
        virtual void setPluckedSettings (const model::PluckedSettings&) {}
        /** Native Mr Instruments (ADR-0207): live state update & opt-in telemetry. */
        virtual void setMrInstrumentState (const model::instruments::MrInstrumentState&) {}
        virtual void setMrInstrumentTelemetryEnabled (bool) noexcept {}
        [[nodiscard]] virtual dsp::mrinstruments::Telemetry mrInstrumentTelemetry() const noexcept { return {}; }
    };

    [[nodiscard]] std::unique_ptr<BuiltInInstrument> createBuiltInInstrument (model::InstrumentKind kind, const std::string& preset);
    /** A Studio Synth playing this patch. */
    [[nodiscard]] std::unique_ptr<BuiltInInstrument> createStudioSynth (const model::synth::Patch&);
    /** A Modeled Plucked Strings instrument with these physical-model settings (F14, ADR-0165). */
    [[nodiscard]] std::unique_ptr<BuiltInInstrument> createPluckedInstrument (const model::PluckedSettings&);
    /** A unified Mr Instrument engine for any of the 65 leads (ADR-0207). */
    [[nodiscard]] std::unique_ptr<BuiltInInstrument> createMrInstrument (const model::instruments::MrInstrumentState&);

    /** Tiny, fast white noise (xorshift32). */
    struct NoiseSource
    {
        std::uint32_t state = 0x9e3779b9u;
        float next() noexcept
        {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return static_cast<float> (static_cast<std::int32_t> (state)) * (1.0f / 2147483648.0f);
        }
    };
}
