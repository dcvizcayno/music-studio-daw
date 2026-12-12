// The mixer channel's own controls (ADR-0069): EQ, stereo tools and the delay line.
#include <ms/dsp/ChannelStrip.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;

namespace
{
    constexpr double sr = 48000.0;

    /** Steady-state gain in dB of the EQ for a sine at `hz`. */
    double measuredGainDb (const ChannelEqSettings& s, double hz)
    {
        ChannelEq eq;
        eq.prepare (sr);
        eq.set (s);
        const int n = 48000;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (0.5 * std::sin (2.0 * std::numbers::pi * hz * i / sr));
        eq.process (l.data(), r.data(), n);
        float peak = 0.0f;
        for (int i = n / 2; i < n; ++i)
            peak = std::max (peak, std::abs (l[static_cast<size_t> (i)]));
        return 20.0 * std::log10 (peak / 0.5);
    }
}

TEST_CASE ("The channel EQ does nothing at rest and shapes each band", "[dsp][channel]")
{
    ChannelEqSettings flat;
    CHECK_FALSE (flat.active());
    CHECK (measuredGainDb (flat, 1000.0) == Approx (0.0).margin (0.01));
    CHECK (ChannelEq::responseDb (flat, sr, 1000.0) == 0.0);

    ChannelEqSettings s;
    s.lowGain = 6.0f;
    s.midGain = -9.0f;
    s.midFreq = 1000.0f;
    s.highGain = 4.0f;
    CHECK (measuredGainDb (s, 30.0) == Approx (6.0).margin (0.5));       // well below the low shelf
    CHECK (measuredGainDb (s, 1000.0) == Approx (-9.0).margin (0.5));    // on the bell
    CHECK (measuredGainDb (s, 18000.0) == Approx (4.0).margin (0.6));    // well above the high shelf
    // The drawn curve matches what is heard.
    for (const double hz : { 30.0, 1000.0, 18000.0 })
        CHECK (ChannelEq::responseDb (s, sr, hz) == Approx (measuredGainDb (s, hz)).margin (0.3));
}

TEST_CASE ("Separation narrows to mono or widens, and swap and invert do what they say", "[dsp][channel]")
{
    auto run = [] (float l0, float r0, bool invert, float separation, bool swap)
    {
        float l = l0, r = r0;
        applyStereoTools (&l, &r, 1, invert, separation, swap);
        return std::pair { l, r };
    };
    {
        const auto [l, r] = run (1.0f, 0.0f, false, 1.0f, false);     // full right: mono
        CHECK (l == Approx (0.5f));
        CHECK (r == Approx (0.5f));
    }
    {
        const auto [l, r] = run (1.0f, 0.0f, false, -1.0f, false);    // full left: side doubled
        CHECK (l == Approx (1.5f));
        CHECK (r == Approx (-0.5f));
    }
    {
        const auto [l, r] = run (0.3f, 0.3f, false, -1.0f, false);    // a mono source stays as it is
        CHECK (l == Approx (0.3f));
        CHECK (r == Approx (0.3f));
    }
    {
        const auto [l, r] = run (0.2f, 0.7f, true, 0.0f, true);        // inverted, then swapped
        CHECK (l == Approx (-0.7f));
        CHECK (r == Approx (-0.2f));
    }
}

TEST_CASE ("The delay line delays by whole samples across blocks", "[dsp][channel]")
{
    StereoDelay d;
    d.allocate (100);
    CHECK (d.capacity() == 100);
    std::vector<float> l (64, 0.0f), r (64, 0.0f);
    l[0] = 1.0f;
    r[0] = -1.0f;
    d.process (l.data(), r.data(), 64, 70);   // the impulse lands in the next block, at 70 - 64
    for (const auto v : l)
        CHECK (v == 0.0f);
    std::fill (l.begin(), l.end(), 0.0f);
    std::fill (r.begin(), r.end(), 0.0f);
    d.process (l.data(), r.data(), 64, 70);
    CHECK (l[6] == 1.0f);
    CHECK (r[6] == -1.0f);

    std::vector<float> pass { 0.25f, 0.5f };
    std::vector<float> pass2 = pass;
    d.process (pass.data(), pass2.data(), 2, 0);   // 0 passes through
    CHECK (pass[1] == 0.5f);
    d.process (pass.data(), pass2.data(), 2, 1000);  // clamped to the capacity, never past it
}
