#include <ms/dsp/ControlRoom.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <numbers>
#include <thread>
#include <vector>

using namespace ms::dsp;
using Catch::Matchers::WithinAbs;

namespace
{
    double rmsOf (const std::vector<float>& v, size_t start = 0) noexcept
    {
        if (start >= v.size())
            return 0.0;
        double sq = 0.0;
        for (size_t i = start; i < v.size(); ++i)
            sq += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return std::sqrt (sq / static_cast<double> (v.size() - start));
    }
}

TEST_CASE ("P2-1 ControlRoom passthrough dim mute mono swap speaker switching room EQ and isolated Cue mix",
           "[p2-1][controlroom][dsp]")
{
    constexpr double sr = 48000.0;
    constexpr int n = 4096;

    ControlRoom cr;
    cr.prepare (sr);

    // 1. Disabled -> bit-exact unity passthrough
    {
        std::vector<float> l (n, 0.42f), r (n, -0.27f);
        const auto lOrig = l;
        const auto rOrig = r;
        float* ptrs[2] { l.data(), r.data() };
        cr.process (ptrs, 2, n);
        CHECK (l == lOrig);
        CHECK (r == rOrig);
    }

    // 2. Dim (-20 dB) & Mute
    {
        ControlRoomState s;
        s.enabled = true;
        s.dim = true;
        s.dimDb = -20.0f;
        cr.setState (s);

        std::vector<float> l (n, 0.5f), r (n, 0.5f);
        float* ptrs[2] { l.data(), r.data() };
        cr.process (ptrs, 2, n);
        // After ~6 ms settling (last half of 4096 samples), gain is -20 dB (0.1x -> 0.05)
        CHECK_THAT (rmsOf (l, n / 2), WithinAbs (0.05, 0.002));

        s.mute = true;
        cr.setState (s);
        std::fill (l.begin(), l.end(), 0.5f);
        std::fill (r.begin(), r.end(), 0.5f);
        cr.process (ptrs, 2, n);
        CHECK (rmsOf (l, n / 2) < 1.0e-4);
    }

    // 3. Mono sum, Swap L/R, and Invert L (side-difference check)
    {
        cr.reset();
        ControlRoomState s;
        s.enabled = true;
        s.mono = true;
        cr.setState (s);
        std::vector<float> l (n, 0.8f), r (n, 0.0f);
        float* ptrs[2] { l.data(), r.data() };
        cr.process (ptrs, 2, n);
        CHECK_THAT (l[n - 1], WithinAbs (0.4f, 0.01f));
        CHECK_THAT (r[n - 1], WithinAbs (0.4f, 0.01f));

        // Identical center signal with Invert L + Mono cancels cleanly to 0 (side check!)
        s.invertLeft = true;
        cr.setState (s);
        std::fill (l.begin(), l.end(), 0.6f);
        std::fill (r.begin(), r.end(), 0.6f);
        cr.process (ptrs, 2, n);
        CHECK (std::abs (l[n - 1]) < 0.005f);
        CHECK (std::abs (r[n - 1]) < 0.005f);
    }

    // 4. Speaker B switching (Out 3-4 with -6 dB trim) + Pre-Room-EQ Cue Mix on Out 5-6
    {
        cr.reset();
        ControlRoomState s;
        s.enabled = true;
        s.activeSpeaker = 1;           // Speaker B
        s.speakers[1].outputPair = 1;  // Out 3-4
        s.speakers[1].trimDb = -6.0f;
        s.roomEqEnabled = true;
        s.lowFreqHz = 200.0f;
        s.lowGainDb = 9.0f;            // strong +9 dB low shelf on monitor speakers ONLY
        s.cueEnabled = true;
        s.cueOutputPair = 2;           // Out 5-6
        s.cueLevelDb = 0.0f;
        cr.setState (s);

        std::vector<float> ch[6];
        for (auto& c : ch)
            c.assign (n, 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const float x = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 80.0 * static_cast<double> (i) / sr));
            ch[0][static_cast<size_t> (i)] = x;
            ch[1][static_cast<size_t> (i)] = x;
        }
        const double inputRms = rmsOf (ch[0], n / 2);

        float* ptrs[6] { ch[0].data(), ch[1].data(), ch[2].data(), ch[3].data(), ch[4].data(), ch[5].data() };
        cr.process (ptrs, 6, n);

        // Out 1-2 silenced when Speaker B is active
        CHECK (rmsOf (ch[0], n / 2) < 1.0e-6);
        CHECK (rmsOf (ch[1], n / 2) < 1.0e-6);
        // Out 3-4 (Speaker B) receives Room-EQ boosted (+9 dB) - 6 dB trim = ~+3 dB net over input
        const double spkBRms = rmsOf (ch[2], n / 2);
        CHECK (spkBRms > inputRms * 1.15);
        // Out 5-6 (Cue Mix) receives CLEAN pre-Room-EQ Master at unity level!
        const double cueRms = rmsOf (ch[4], n / 2);
        CHECK_THAT (cueRms, WithinAbs (inputRms, 0.005));
    }

    // 5. Graceful fallback to Out 1-2 when hardware only has 2 outputs
    {
        cr.reset();
        ControlRoomState s;
        s.enabled = true;
        s.activeSpeaker = 2;           // Speaker C -> pair 2 (Out 5-6), unavailable on 2-ch interface
        s.speakers[2].outputPair = 2;
        s.speakers[2].trimDb = 0.0f;
        cr.setState (s);

        std::vector<float> l (n, 0.3f), r (n, 0.3f);
        float* ptrs[2] { l.data(), r.data() };
        cr.process (ptrs, 2, n);
        CHECK_THAT (rmsOf (l, n / 2), WithinAbs (0.3, 0.01));
    }
}

TEST_CASE ("P2-1 ControlRoom handles concurrent message-thread state updates and audio-thread processing without races",
           "[p2-1][controlroom][threads]")
{
    ControlRoom cr;
    cr.prepare (48000.0);

    std::atomic<bool> stop { false };
    std::thread uiThread ([&]
    {
        int iter = 0;
        while (! stop.load (std::memory_order_relaxed))
        {
            ControlRoomState s;
            s.enabled = true;
            s.dim = (iter % 2) == 0;
            s.mono = (iter % 3) == 0;
            s.roomEqEnabled = (iter % 5) != 0;
            s.lowGainDb = static_cast<float> ((iter % 13) - 6);
            s.activeSpeaker = iter % 3;
            s.cueEnabled = (iter % 2) == 1;
            cr.setState (s);
            ++iter;
        }
    });

    std::vector<float> ch[6];
    for (auto& c : ch)
        c.assign (256, 0.2f);
    float* ptrs[6] { ch[0].data(), ch[1].data(), ch[2].data(), ch[3].data(), ch[4].data(), ch[5].data() };

    bool allFinite = true;
    for (int b = 0; b < 400; ++b)
    {
        std::fill (ch[0].begin(), ch[0].end(), 0.2f);
        std::fill (ch[1].begin(), ch[1].end(), 0.2f);
        cr.process (ptrs, 6, 256);
        for (int c = 0; c < 6; ++c)
            for (float v : ch[c])
                if (! std::isfinite (v))
                    allFinite = false;
    }

    stop.store (true, std::memory_order_relaxed);
    uiThread.join();
    CHECK (allFinite);
}
