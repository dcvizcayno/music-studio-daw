#include "../../src/engine-juce/src/project/BuiltInInstruments.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace ms;

namespace
{
    constexpr double rate = 48000.0;

    std::vector<float> hit (model::InstrumentKind kind, const std::string& style, double seconds = 2.5)
    {
        auto drum = engine::createBuiltInInstrument (kind, style);
        REQUIRE (drum != nullptr);
        drum->prepare (rate);
        const auto n = static_cast<int> (rate * seconds);
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        constexpr int block = 480;
        for (int start = 0; start < n; start += block)
        {
            juce::MidiBuffer events;
            if (start == 0)
                events.addEvent (juce::MidiMessage::noteOn (10, 36, static_cast<juce::uint8> (127)), 0);
            drum->render (l.data() + start, r.data() + start, std::min (block, n - start), events);
        }
        return l;
    }

    /** The last sample louder than -60 dB of the peak, in seconds. */
    double tail (const std::vector<float>& a)
    {
        float peak = 0.0f;
        for (auto v : a) peak = std::max (peak, std::abs (v));
        for (size_t i = a.size(); i-- > 0;)
            if (std::abs (a[i]) > peak * 0.001f)
                return static_cast<double> (i) / rate;
        return 0.0;
    }

    /** The kick exactly as it was before styles (ADR-0095), for one full-velocity hit. */
    std::vector<float> legacyKick (size_t n)
    {
        engine::NoiseSource noise;
        std::vector<float> out (n);
        const float dt = 1.0f / static_cast<float> (rate);
        float t = 0.0f, phase = 0.0f;
        for (size_t i = 0; i < n && t <= 0.9f; ++i)
        {
            const float freq = 48.0f + 120.0f * std::exp (-t * 32.0f);
            phase += 6.28318530718f * freq * dt;
            const float body = std::sin (phase) * std::exp (-t * 6.5f);
            const float click = noise.next() * std::exp (-t * 400.0f) * 0.3f;
            out[i] = std::tanh ((body + click) * 1.6f) * 0.9f;
            t += dt;
        }
        return out;
    }
}

TEST_CASE ("Drum styles: the standard kick is the original sound, styles change it", "[drums]")
{
    const auto standard = hit (model::InstrumentKind::kick, "standard");
    const auto legacy = legacyKick (standard.size());
    float diff = 0.0f;
    for (size_t i = 0; i < standard.size(); ++i)
        diff = std::max (diff, std::abs (standard[i] - legacy[i]));
    CHECK (diff < 1.0e-6f);
    CHECK (hit (model::InstrumentKind::kick, "keys") == standard);   // older songs keep their kick

    CHECK (tail (hit (model::InstrumentKind::kick, "808")) > tail (standard) + 0.4);
    CHECK (tail (hit (model::InstrumentKind::kick, "tight")) < tail (standard));
}

TEST_CASE ("Drum styles: snare styles sound different and stay in range", "[drums]")
{
    const auto standard = hit (model::InstrumentKind::snare, "standard", 1.0);
    for (const auto* style : { "tight", "fat", "rim", "brush", "clap" })
    {
        INFO (style);
        const auto s = hit (model::InstrumentKind::snare, style, 1.0);
        CHECK (s != standard);
        float peak = 0.0f;
        for (auto v : s) peak = std::max (peak, std::abs (v));
        CHECK (peak > 0.05f);
        CHECK (peak < 2.0f);
    }
    CHECK (tail (hit (model::InstrumentKind::snare, "fat", 1.0)) > tail (hit (model::InstrumentKind::snare, "tight", 1.0)));
}

TEST_CASE ("Drum styles: hats, cymbals and toms (ADR-0096)", "[drums]")
{
    using K = model::InstrumentKind;
    // Older songs store "keys" on drums: they keep the original sounds.
    CHECK (hit (K::hat, "keys", 0.5) == hit (K::hat, "standard", 0.5));
    CHECK (hit (K::openHat, "keys", 1.2) == hit (K::openHat, "standard", 1.2));
    CHECK (hit (K::tom, "keys", 1.0) == hit (K::tom, "standard", 1.0));

    CHECK (tail (hit (K::hat, "pedal", 0.5)) < tail (hit (K::hat, "standard", 0.5)));
    CHECK (tail (hit (K::openHat, "ride", 3.0)) > tail (hit (K::openHat, "standard", 3.0)));
    CHECK (tail (hit (K::openHat, "crash", 3.5)) > 1.5);
    CHECK (tail (hit (K::tom, "low", 1.2)) > tail (hit (K::tom, "high", 1.2)));
    for (const auto* style : { "conga", "cowbell", "clave", "high", "low" })
    {
        INFO (style);
        const auto s = hit (K::tom, style, 1.0);
        float peak = 0.0f;
        for (auto v : s) peak = std::max (peak, std::abs (v));
        CHECK (peak > 0.05f);
        CHECK (peak < 2.0f);
    }
}
