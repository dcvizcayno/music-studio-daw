#include <ms/engine/UmpDecoder.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace ms;
using Catch::Approx;

namespace
{
    struct Out
    {
        std::vector<std::vector<std::uint8_t>> midi1;
        std::vector<model::NoteDetail> details;
    };

    void feed (engine::UmpDecoder& d, std::vector<std::uint32_t> words, Out& out)
    {
        d.feed (words.data(), words.size(),
                [&out] (const std::uint8_t* b, int n) { out.midi1.emplace_back (b, b + n); },
                [&out] (const model::NoteDetail& nd) { out.details.push_back (nd); });
    }

    // MIDI 2.0 channel voice word 0: type 4, group, status | channel, two data bytes.
    std::uint32_t w0 (std::uint8_t status, std::uint8_t channel, std::uint8_t a, std::uint8_t b = 0, std::uint8_t group = 0)
    {
        return 0x40000000u | (static_cast<std::uint32_t> (group) << 24) | (static_cast<std::uint32_t> (status | channel) << 16)
             | (static_cast<std::uint32_t> (a) << 8) | b;
    }
}

TEST_CASE ("UMP packet sizes follow the message type", "[engine][ump]")
{
    CHECK (engine::UmpDecoder::packetWords (0x2) == 1);
    CHECK (engine::UmpDecoder::packetWords (0x4) == 2);
    CHECK (engine::UmpDecoder::packetWords (0xb) == 3);
    CHECK (engine::UmpDecoder::packetWords (0x5) == 4);
    CHECK (engine::UmpDecoder::packetWords (0xf) == 4);
}

TEST_CASE ("A MIDI 2.0 note keeps its 16-bit velocity and per-note detail", "[engine][ump]")
{
    engine::UmpDecoder d;
    Out out;
    feed (d, { w0 (0x90, 2, 64), 0x8000u << 16 }, out);                     // note on, velocity 0x8000
    feed (d, { w0 (0x60, 2, 64), 0xc0000000u }, out);                       // per-note bend +half range
    feed (d, { w0 (0x00, 2, 64, 10), 0x00000000u }, out);                   // per-note pan hard left
    feed (d, { w0 (0x10, 2, 64, 74), 0xffffffffu }, out);                   // per-note brightness full
    feed (d, { w0 (0x80, 2, 64), 0 }, out);                                 // note off

    REQUIRE (out.midi1.size() == 2);
    CHECK (out.midi1[0] == std::vector<std::uint8_t> { 0x92, 64, 64 });    // 0x8000 >> 9
    CHECK (out.midi1[1][0] == 0x82);
    REQUIRE (out.details.size() == 1);
    const auto& n = out.details[0];
    CHECK (n.key == 64);
    CHECK (n.velocity == Approx (0x8000 / 65535.0).margin (1.0e-5));
    CHECK (n.finePitch == Approx (1.0f));    // +1 semitone of a 2 semitone range: the top of Note's range
    CHECK (n.pan == Approx (0.0f));
    CHECK (n.modX == Approx (1.0f));
    CHECK (n.modY == Approx (0.5f));         // never sent
}

TEST_CASE ("Other MIDI 2.0 messages arrive as MIDI 1.0", "[engine][ump]")
{
    engine::UmpDecoder d;
    Out out;
    feed (d, { w0 (0x90, 0, 60), 0x0001u << 16 }, out);                     // the quietest note is still a note
    feed (d, { w0 (0xb0, 0, 1), 0xffffffffu }, out);                        // CC 1 full
    feed (d, { w0 (0xe0, 0, 0), 0x80000000u }, out);                        // pitch bend centre
    feed (d, { w0 (0xc0, 0, 0, 1), (5u << 24) | (3u << 8) | 7u }, out);     // program 5 with bank 3/7
    feed (d, { w0 (0xd0, 0, 0), 0x80000000u }, out);                        // channel pressure half
    feed (d, { 0x20934050u }, out);                                          // a MIDI 1.0 packet passes through

    REQUIRE (out.midi1.size() == 8);
    CHECK (out.midi1[0] == std::vector<std::uint8_t> { 0x90, 60, 1 });
    CHECK (out.midi1[1] == std::vector<std::uint8_t> { 0xb0, 1, 127 });
    CHECK (out.midi1[2] == std::vector<std::uint8_t> { 0xe0, 0x00, 0x40 });  // 8192
    CHECK (out.midi1[3] == std::vector<std::uint8_t> { 0xb0, 0, 3 });
    CHECK (out.midi1[4] == std::vector<std::uint8_t> { 0xb0, 32, 7 });
    CHECK (out.midi1[5] == std::vector<std::uint8_t> { 0xc0, 5 });
    CHECK (out.midi1[6] == std::vector<std::uint8_t> { 0xd0, 64 });
    CHECK (out.midi1[7] == std::vector<std::uint8_t> { 0x93, 0x40, 0x50 });
    CHECK (out.details.empty());   // no note ended
}

TEST_CASE ("Per-note detail before a note-on, or for another key, is ignored", "[engine][ump]")
{
    engine::UmpDecoder d;
    Out out;
    feed (d, { w0 (0x60, 0, 61), 0xffffffffu }, out);
    feed (d, { w0 (0x90, 0, 60), 0xffffu << 16 }, out);
    feed (d, { w0 (0x80, 0, 60), 0 }, out);
    feed (d, { w0 (0x80, 0, 60), 0 }, out);   // a second off reports nothing
    REQUIRE (out.details.size() == 1);
    CHECK (out.details[0].finePitch == 0.5f);
    CHECK (out.details[0].velocity == Approx (1.0f));
}
