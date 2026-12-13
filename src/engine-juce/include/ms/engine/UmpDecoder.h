#pragma once

#include <ms/model/Recording.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>

/** Reads Universal MIDI Packets from a MIDI 2.0 keyboard (ADR-0104). Every channel voice message
    comes out as its MIDI 1.0 version, so playback, the monitor and recording work as before; on
    top, each finished note comes out with what MIDI 2.0 adds: its 16-bit velocity and its per-note
    pitch bend, pan and two per-note controllers. No JUCE: the engine feeds it the words. */
namespace ms::engine
{
    class UmpDecoder
    {
    public:
        /** Up to 3 bytes of a MIDI 1.0 channel message. */
        using Midi1Sink = std::function<void (const std::uint8_t* bytes, int size)>;
        using DetailSink = std::function<void (const model::NoteDetail&)>;

        /** Per-note pitch bend range in semitones each way. The MIDI 2.0 protocol lets a device set
            it; 2 is what this decoder assumes until told otherwise. */
        double perNoteBendSemitones = 2.0;

        /** Feeds one packet (1 to 4 words). Unknown packets are skipped. */
        void feed (const std::uint32_t* words, std::size_t count, const Midi1Sink& midi1, const DetailSink& detail);

        void reset() noexcept;

        /** Number of 32-bit words in a packet of message type `mt` (the top 4 bits of word 0). */
        [[nodiscard]] static std::size_t packetWords (std::uint8_t mt) noexcept;

    private:
        struct Held
        {
            bool on = false;
            model::NoteDetail detail;
        };
        std::array<Held, 16 * 128> held {};   // channel, key (groups share them: one keyboard)
        Held& at (int channel, int key) noexcept { return held[static_cast<std::size_t> (channel * 128 + key)]; }
    };
}
