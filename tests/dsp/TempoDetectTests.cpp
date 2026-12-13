#include <ms/dsp/TempoDetect.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <vector>

using namespace ms::dsp;

namespace
{
    constexpr double rate = 44100.0;

    /** A drum loop: kick on 1 and 3, snare on 2 and 4, hats on eighths, with a little swing
        in level so it is not a pure click train. */
    std::vector<float> loop (double bpm, double seconds, double startOffset = 0.0)
    {
        std::vector<float> out (static_cast<size_t> (seconds * rate), 0.0f);
        std::uint32_t noise = 12345;
        const auto rnd = [&noise] { noise = noise * 1664525u + 1013904223u; return static_cast<float> (noise >> 8) / 8388608.0f - 1.0f; };
        const auto beat = 60.0 / bpm;
        for (int k = 0;; ++k)
        {
            const auto t0 = startOffset + k * beat * 0.5;   // eighths
            if (t0 >= seconds)
                break;
            const auto s0 = static_cast<size_t> (t0 * rate);
            const bool onBeat = k % 2 == 0;
            const int beatIndex = k / 2;
            for (size_t i = 0; i < static_cast<size_t> (0.25 * rate) && s0 + i < out.size(); ++i)
            {
                const auto t = static_cast<double> (i) / rate;
                float v = 0.0f;
                v += 0.25f * static_cast<float> (std::exp (-t * 60.0)) * rnd();                          // hat
                if (onBeat && beatIndex % 2 == 0)
                    v += 0.8f * static_cast<float> (std::exp (-t * 18.0) * std::sin (2.0 * 3.14159265 * 55.0 * t));   // kick
                if (onBeat && beatIndex % 2 == 1)
                    v += 0.5f * static_cast<float> (std::exp (-t * 25.0)) * rnd();                         // snare
                out[s0 + i] += v;
            }
        }
        return out;
    }
}

TEST_CASE ("Tempo detection finds the tempo of drum loops (ADR-0089)", "[tempo]")
{
    for (const double bpm : { 85.0, 92.0, 100.0, 110.0, 120.0, 128.0, 140.0, 150.0 })
    {
        const auto audio = loop (bpm, 20.0, 0.13);
        const auto e = tempo::detect (audio.data(), audio.size(), rate);
        INFO ("true tempo " << bpm << ", detected " << e.bpm);
        CHECK (std::abs (e.bpm - bpm) <= 1.0);
        CHECK (e.confidence > 0.2);
        CHECK_FALSE (e.alternatives.empty());
    }
}

TEST_CASE ("A fast tempo may read as half, and the other reading is offered (ADR-0089)", "[tempo]")
{
    const auto audio = loop (174.0, 20.0);
    const auto e = tempo::detect (audio.data(), audio.size(), rate);
    INFO ("detected " << e.bpm);
    const bool full = std::abs (e.bpm - 174.0) <= 1.5, half = std::abs (e.bpm - 87.0) <= 1.0;
    REQUIRE ((full || half));
    bool offered = false;
    for (const auto alt : e.alternatives)
        offered = offered || std::abs (alt - (full ? 87.0 : 174.0)) <= 1.5;
    CHECK (offered);
}

TEST_CASE ("Silence and short audio give no tempo (ADR-0089)", "[tempo]")
{
    const std::vector<float> silence (static_cast<size_t> (10.0 * rate), 0.0f);
    CHECK (tempo::detect (silence.data(), silence.size(), rate).bpm == 0.0);
    const auto shortLoop = loop (120.0, 2.0);
    CHECK (tempo::detect (shortLoop.data(), shortLoop.size(), rate).bpm == 0.0);
    CHECK (tempo::detect (nullptr, 0, rate).bpm == 0.0);
}

TEST_CASE ("Detected tempos are tidied for display (ADR-0089)", "[tempo]")
{
    CHECK (tempo::tidy (119.9) == 120.0);
    CHECK (tempo::tidy (120.12) == 120.0);
    CHECK (tempo::tidy (97.46) == 97.5);
    CHECK (tempo::tidy (0.0) == 0.0);
}

TEST_CASE ("Only a clip off the song tempo asks what to do (ADR-0089)", "[tempo]")
{
    tempo::Estimate e;
    e.bpm = 92.0;
    CHECK (tempo::differsFromSong (e, 120.0));
    CHECK_FALSE (tempo::differsFromSong (e, 92.3));
    CHECK_FALSE (tempo::differsFromSong (e, 184.0));   // double: the clip already lines up
    CHECK_FALSE (tempo::differsFromSong (e, 46.0));
    e.bpm = 0.0;
    CHECK_FALSE (tempo::differsFromSong (e, 120.0));   // nothing found: nothing to ask
}
