#pragma once

#include "BuiltInInstruments.h"
#include "NoteExpression.h"

#include <ms/engine/ProjectPlayer.h>

#include <array>
#include <memory>

namespace ms::engine
{
    /** The sampler instrument (ADR-0065): one decoded audio file played back per note, pitched
        from its root key, with a volume envelope, one-shot or held playback, reverse, and a cut
        group (a note in a group silences what the group was playing). Real-time safe after
        prepare(): voices are fixed and the sample is shared, read only. MIDI understood: note
        on and off, pitch bend (2 semitones), CC 7 and 11 (level), CC 64 (sustain), CC 120 and
        123 (cut everything quickly: how other members of the cut group stop it), and the
        player's per-note pan, fine pitch, slides and portamento (ADR-0068, NoteExpression.h). */
    class SamplerInstrument final : public BuiltInInstrument
    {
    public:
        SamplerInstrument (std::shared_ptr<const AudioAsset> sample, const model::SamplerSettings&);

        void prepare (double sampleRate) override;
        void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept override;
        void allNotesOff() noexcept override;

        [[nodiscard]] bool hasSample() const noexcept { return asset != nullptr && asset->buffer.getNumSamples() > 1; }

    private:
        enum class Stage { off, attack, decay, sustain, release };
        struct Voice
        {
            Stage stage = Stage::off;
            int key = -1;
            double position = 0.0, rate = 1.0;   // in source frames
            float level = 0.0f, gain = 1.0f;     // envelope level, velocity gain
            float releaseStep = 0.0f;            // per output sample while releasing
            bool held = false;                   // released by the sustain pedal later
            std::uint32_t age = 0;
            float panL = 1.0f, panR = 1.0f;      // the note's own pan (ADR-0068)
            expression::Glide glide;             // fine pitch, slides and portamento, in semitones
            double pitchRatio = 1.0;             // 2^(glide/12)
            float fine = 0.0f;                   // the note's fine pitch, kept under slides
        };

        void noteOn (int key, float velocity) noexcept;
        void noteOff (int key) noexcept;
        void cutAll (float seconds) noexcept;
        void startRelease (Voice&, float seconds) noexcept;
        void handle (const juce::uint8* data, int size) noexcept;
        void renderVoices (float* left, float* right, int numSamples) noexcept;

        std::shared_ptr<const AudioAsset> asset;
        model::SamplerSettings settings;
        float sampleRate = 48000.0f;
        float bend = 1.0f, volume = 1.0f, expression = 1.0f;
        bool sustainDown = false;
        std::uint32_t counter = 0;
        std::array<Voice, 32> voices {};
        expression::Pending pending;
    };
}
