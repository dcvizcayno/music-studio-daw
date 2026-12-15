#pragma once

#include "BuiltInInstruments.h"
#include "NoteExpression.h"

#include <ms/engine/ProjectPlayer.h>

#include <array>
#include <memory>
#include <vector>

namespace ms::engine
{
    /** One loaded sample zone bound to its immutable decoded AudioAsset (F09, ADR-0161). */
    struct SamplerZoneAsset
    {
        model::SamplerZone zone;
        std::shared_ptr<const AudioAsset> asset;
    };

    /** The sampler instrument (ADR-0065; extended with F09 multi-zone mapping, ADR-0161): plays
        either a single decoded sample or multi-zone key/velocity/round-robin/release layers.
        Real-time safe after prepare(): voices are fixed and assets are immutable, read-only. */
    class SamplerInstrument final : public BuiltInInstrument
    {
    public:
        SamplerInstrument (std::shared_ptr<const AudioAsset> sample, const model::SamplerSettings&,
                           std::vector<SamplerZoneAsset> multiZones = {});

        void prepare (double sampleRate) override;
        void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept override;
        void allNotesOff() noexcept override;

        [[nodiscard]] bool hasSample() const noexcept;

    private:
        enum class Stage { off, attack, decay, sustain, release };
        struct Voice
        {
            Stage stage = Stage::off;
            int key = -1;
            const AudioAsset* sample = nullptr;  // non-owning pointer into immutable asset/zones
            bool isReleaseSample = false;
            double position = 0.0, rate = 1.0;   // in source frames
            float level = 0.0f, gain = 1.0f;     // envelope level, velocity * zone gain
            float releaseStep = 0.0f;            // per output sample while releasing
            bool held = false;                   // released by the sustain pedal later
            std::uint32_t age = 0;
            float panL = 1.0f, panR = 1.0f;      // the note's own pan (ADR-0068)
            expression::Glide glide;             // fine pitch, slides and portamento, in semitones
            double pitchRatio = 1.0;             // 2^(glide/12)
            float fine = 0.0f;                   // the note's fine pitch, kept under slides
        };

        void triggerZone (const AudioAsset* sample, int key, int rootKey, float tuneCents,
                          float gainDb, float velocity, bool releaseVoice) noexcept;
        void noteOn (int key, int vel7) noexcept;
        void noteOff (int key) noexcept;
        void triggerReleaseZones (int key, int vel7) noexcept;
        void cutAll (float seconds) noexcept;
        void startRelease (Voice&, float seconds) noexcept;
        void handle (const juce::uint8* data, int size) noexcept;
        void renderVoices (float* left, float* right, int numSamples) noexcept;

        std::shared_ptr<const AudioAsset> asset;
        std::vector<SamplerZoneAsset> zones;
        model::SamplerSettings settings;
        float sampleRate = 48000.0f;
        float bend = 1.0f, volume = 1.0f, expression = 1.0f;
        bool sustainDown = false;
        std::uint32_t counter = 0;
        std::array<std::uint32_t, 128> rrCounter {};
        std::array<int, 128> lastKeyVelocity {};
        std::array<Voice, 48> voices {};
        expression::Pending pending;
    };
}
