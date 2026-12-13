#include <ms/engine/UmpDecoder.h>

#include <algorithm>

namespace ms::engine
{
    namespace
    {
        // MIDI 2.0 to MIDI 1.0 value scaling (the UMP specification's translation: keep the top bits).
        std::uint8_t to7 (std::uint32_t v32) noexcept { return static_cast<std::uint8_t> (v32 >> 25); }
        std::uint8_t to7From16 (std::uint16_t v16) noexcept { return static_cast<std::uint8_t> (v16 >> 9); }
        float unit32 (std::uint32_t v) noexcept { return static_cast<float> (static_cast<double> (v) / 4294967295.0); }
    }

    std::size_t UmpDecoder::packetWords (std::uint8_t mt) noexcept
    {
        switch (mt & 0xf)
        {
            case 0x0: case 0x1: case 0x2: case 0x6: case 0x7: return 1;
            case 0x3: case 0x4: case 0x8: case 0x9: case 0xa: return 2;
            case 0xb: case 0xc: return 3;
            default: return 4;
        }
    }

    void UmpDecoder::reset() noexcept
    {
        held.fill ({});
    }

    void UmpDecoder::feed (const std::uint32_t* words, std::size_t count, const Midi1Sink& midi1, const DetailSink& detail)
    {
        if (words == nullptr || count == 0)
            return;
        const auto w0 = words[0];
        const auto mt = static_cast<std::uint8_t> (w0 >> 28);
        const auto status = static_cast<std::uint8_t> ((w0 >> 16) & 0xf0);
        const auto channel = static_cast<int> ((w0 >> 16) & 0xf);
        const auto b1 = static_cast<std::uint8_t> ((w0 >> 8) & 0x7f), b2 = static_cast<std::uint8_t> (w0 & 0x7f);
        auto send = [&midi1] (std::uint8_t a, std::uint8_t b, std::uint8_t c, int size)
        {
            if (! midi1)
                return;
            const std::uint8_t bytes[3] { a, b, c };
            midi1 (bytes, size);
        };
        const auto st = static_cast<std::uint8_t> (status | channel);

        if (mt == 0x2)   // MIDI 1.0 channel voice in a packet: pass through
        {
            const auto size = (status == 0xc0 || status == 0xd0) ? 2 : 3;
            send (st, b1, b2, size);
            return;
        }
        if (mt != 0x4 || count < 2)
            return;   // only MIDI 2.0 channel voice messages carry what this decoder reads

        const auto w1 = words[1];
        switch (status)
        {
            case 0x90:   // note on: 16-bit velocity in the top half of word 1
            {
                const auto v16 = static_cast<std::uint16_t> (w1 >> 16);
                auto v7 = to7From16 (v16);
                if (v7 == 0) v7 = 1;   // a MIDI 2.0 note-on with velocity 0 is still a note-on
                send (st, b1, v7, 3);
                auto& h = at (channel, b1);
                h = { true, {} };
                h.detail.key = b1;
                h.detail.velocity = static_cast<float> (v16) / 65535.0f;
                break;
            }
            case 0x80:   // note off
            {
                send (st, b1, to7From16 (static_cast<std::uint16_t> (w1 >> 16)), 3);
                auto& h = at (channel, b1);
                if (h.on)
                {
                    h.on = false;
                    if (detail)
                        detail (h.detail);
                }
                break;
            }
            case 0xa0: send (st, b1, to7 (w1), 3); break;           // poly pressure
            case 0xb0: send (st, b1, to7 (w1), 3); break;           // controller
            case 0xd0: send (st, to7 (w1), 0, 2); break;            // channel pressure
            case 0xc0:                                              // program change, with an optional bank
            {
                if ((w0 & 1u) != 0)
                {
                    send (static_cast<std::uint8_t> (0xb0 | channel), 0, static_cast<std::uint8_t> ((w1 >> 8) & 0x7f), 3);
                    send (static_cast<std::uint8_t> (0xb0 | channel), 32, static_cast<std::uint8_t> (w1 & 0x7f), 3);
                }
                send (st, static_cast<std::uint8_t> ((w1 >> 24) & 0x7f), 0, 2);
                break;
            }
            case 0xe0:                                              // pitch bend: keep the top 14 bits
            {
                const auto v14 = w1 >> 18;
                send (st, static_cast<std::uint8_t> (v14 & 0x7f), static_cast<std::uint8_t> ((v14 >> 7) & 0x7f), 3);
                break;
            }
            case 0x60:                                              // per-note pitch bend (no MIDI 1.0 version)
            {
                auto& h = at (channel, b1);
                if (! h.on)
                    break;
                const auto bend = (static_cast<double> (w1) - 2147483648.0) / 2147483648.0;   // -1 .. 1
                const auto semis = bend * perNoteBendSemitones;
                h.detail.finePitch = static_cast<float> (std::clamp (0.5 + semis * 0.5, 0.0, 1.0));   // Note: one semitone each way
                break;
            }
            case 0x00:                                              // registered per-note controller
            case 0x10:                                              // assignable per-note controller
            {
                auto& h = at (channel, b1);
                if (! h.on)
                    break;
                const auto index = static_cast<int> (w0 & 0xff);
                const auto value = unit32 (w1);
                if (status == 0x00 && index == 10)
                    h.detail.pan = value;                           // registered #10: pan
                else if (index == 74)
                    h.detail.modX = value;                          // #74: brightness, our modX (filter cutoff)
                else if (index == 71)
                    h.detail.modY = value;                          // #71: timbre, our modY (filter resonance)
                break;
            }
            default: break;   // RPN, NRPN and per-note management have no MIDI 1.0 voice message here
        }
    }
}
