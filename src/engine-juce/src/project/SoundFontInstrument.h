#pragma once

#include "BuiltInInstruments.h"

#include <memory>
#include <string>

struct tsf;

namespace ms::engine
{
    /** A loaded SoundFont 2 bank (TinySoundFont). Instruments play private copies that
        share its sample data. */
    class SoundFontBank
    {
    public:
        explicit SoundFontBank (tsf* loaded) noexcept : font (loaded) {}
        ~SoundFontBank();
        SoundFontBank (const SoundFontBank&) = delete;
        SoundFontBank& operator= (const SoundFontBank&) = delete;

        [[nodiscard]] tsf* get() const noexcept { return font; }

    private:
        tsf* font = nullptr;
    };

    /** The bank at `utf8Path` (empty = the default), loaded once and shared. Null with an
        error message if it cannot be read. Message thread. */
    [[nodiscard]] std::shared_ptr<SoundFontBank> openSoundFont (const std::string& utf8Path, std::string& error);

    /** One General MIDI sound (a bank and program) played from a SoundFont. Real-time safe
        after prepare(): voices and the channel are allocated there. */
    class SoundFontInstrument final : public BuiltInInstrument
    {
    public:
        SoundFontInstrument (std::shared_ptr<SoundFontBank> bank, int bankNumber, int program);
        ~SoundFontInstrument() override;

        void prepare (double sampleRate) override;
        void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept override;
        void allNotesOff() noexcept override;

        /** True when the bank has the requested sound (otherwise its nearest one plays). */
        [[nodiscard]] bool hasExactPreset() const noexcept { return exact; }

    private:
        void renderSpan (float* left, float* right, int numSamples) noexcept;
        void handle (const juce::uint8* data, int size) noexcept;

        static constexpr int maxSpan = 2048;
        static constexpr int maxVoices = 96;

        std::shared_ptr<SoundFontBank> shared;
        tsf* voice = nullptr;   // private copy: its own voices and channel, the bank's samples
        int bankNumber = 0, program = 0;
        bool exact = false;
        std::vector<float> scratch;   // left span, then right span
    };
}
