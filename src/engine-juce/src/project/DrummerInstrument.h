#pragma once

#include "BuiltInInstruments.h"
#include "NoteExpression.h"

#include <ms/engine/ProjectPlayer.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ms::engine
{
    /** The decoded sound of every layer of every pad, in kit order; null where it could not load. */
    using DrummerSounds = std::vector<std::vector<std::shared_ptr<const AudioAsset>>>;

    /** Renders a built-in drum sound (model::drummer::FactorySound ids) once and shares it while
        any kit uses it. Null with an error when the drum set is missing. Message thread. */
    [[nodiscard]] std::shared_ptr<const AudioAsset> factoryDrumSound (const std::string& id, std::string& error);

    /** While one exists, the drum set stays open once the first built-in sound needed it, so a
        whole kit loads the SoundFont once. Costs nothing when every sound is already rendered. */
    class FactoryDrumSession
    {
    public:
        FactoryDrumSession();
        ~FactoryDrumSession();
        FactoryDrumSession (const FactoryDrumSession&) = delete;
        FactoryDrumSession& operator= (const FactoryDrumSession&) = delete;
    };

    /** Mr Drummer (ADR-0226): 32 pads with velocity layers, choke groups and envelopes.
        A new kit is handed over with one atomic store, so editing never stops a ringing drum;
        the audio thread neither locks, allocates nor frees. */
    class DrummerInstrument final : public BuiltInInstrument
    {
    public:
        /** Where a pad's sound is added, for the next render(). Null = silent. */
        struct Route
        {
            float* left = nullptr;
            float* right = nullptr;
            float gainLeft = 1.0f, gainRight = 1.0f;
        };
        using Routes = std::array<Route, static_cast<size_t> (model::drummer::padCount)>;

        DrummerInstrument (const model::drummer::Kit&, DrummerSounds);
        ~DrummerInstrument() override;

        /** Message thread. */
        void setKit (const model::drummer::Kit&, DrummerSounds);

        void prepare (double sampleRate) override;
        /** Every pad into left/right. */
        void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept override;
        /** Each pad to its own route. Audio thread. */
        void renderRouted (const Routes&, int numSamples, const juce::MidiBuffer& events) noexcept;
        void allNotesOff() noexcept override;

        /** Any thread: how often each pad was hit, and how hard last. */
        [[nodiscard]] DrummerHits hits() const noexcept;

        static constexpr int maxVoices = 96;

    private:
        struct Layer
        {
            std::shared_ptr<const AudioAsset> sound;
            float volume = 1.0f, pan = 0.0f, tune = 0.0f;
            bool reverse = false;
            int low = 1, high = 127;
        };
        struct Pad
        {
            int note = 0, cut = 0, cutBy = 0;
            float volume = 0.8f, pan = 0.0f, pitch = 0.0f;
            bool audible = true, scaleVolume = true;
            model::drummer::LayerPlay play = model::drummer::LayerPlay::together;
            model::drummer::Envelope volumeEnv, panEnv;
            std::vector<Layer> layers;
        };
        /** A kit as the audio thread reads it: numbers and sounds, no text. */
        struct Compiled
        {
            std::uint64_t serial = 0;
            std::array<Pad, static_cast<size_t> (model::drummer::padCount)> pads;
        };
        struct Voice
        {
            const AudioAsset* sound = nullptr;   // null = free
            std::uint64_t serial = 0;            // the kit that keeps `sound` alive
            std::uint32_t age = 0;
            int pad = 0, key = 0;
            double position = 0.0, baseRate = 1.0;
            float hitGain = 1.0f, layerPan = 0.0f, tune = 0.0f;
            bool reverse = false, released = false;
            float time = 0.0f, releaseTime = 0.0f;          // seconds since the hit, since its end
            float volumeAtRelease = 1.0f, panAtRelease = 0.0f;
            float choke = 1.0f, chokeStep = 0.0f;
            float left = 0.0f, right = 0.0f;                // gains reached so far
        };

        [[nodiscard]] static std::unique_ptr<const Compiled> compile (const model::drummer::Kit&, DrummerSounds, std::uint64_t serial);
        void noteOn (int key, int velocity) noexcept;
        void hit (int padIndex, int key, int velocity, const expression::NextNote&) noexcept;
        void start (int padIndex, int key, const Layer&, float gain, const expression::NextNote&) noexcept;
        void noteOff (int key) noexcept;
        void chokeVoice (Voice&) noexcept;
        void handle (const juce::uint8* data, int size) noexcept;
        void renderVoices (const Routes&, int offset, int numSamples) noexcept;
        void targetGains (const Voice&, const Pad&, float& left, float& right) const noexcept;

        std::vector<std::unique_ptr<const Compiled>> kits;   // message thread; the audio thread only borrows
        std::uint64_t lastSerial = 0;
        std::atomic<const Compiled*> incoming { nullptr };
        std::atomic<std::uint64_t> oldestInUse { 0 };

        const Compiled* kit = nullptr;   // audio thread from here on
        float sampleRate = 48000.0f;
        float bend = 1.0f, channelVolume = 1.0f, channelExpression = 1.0f;
        std::uint32_t counter = 0;
        NoiseSource dice;
        std::array<int, static_cast<size_t> (model::drummer::padCount)> lastLayer {};
        std::array<Voice, maxVoices> voices {};
        expression::Pending pending;

        std::array<std::atomic<std::uint32_t>, static_cast<size_t> (model::drummer::padCount)> hitCounts {};
        std::array<std::atomic<int>, static_cast<size_t> (model::drummer::padCount)> hitVelocities {};
    };
}
