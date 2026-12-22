#include <ms/dsp/Effects.h>
#include <ms/dsp/InsertTap.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

using ms::dsp::InsertTap;

namespace
{
    /** Passes `n` samples through the tap: input `v`, output `v` * 2, right the negative of left. */
    void pass (InsertTap& tap, int n, float v)
    {
        std::vector<float> l (static_cast<size_t> (n), v), r (static_cast<size_t> (n), -v);
        tap.begin (l.data(), r.data(), n);
        for (auto* lane : { &l, &r })
            for (auto& s : *lane)
                s *= 2.0f;
        tap.end (l.data(), r.data(), n);
    }

    struct Read
    {
        explicit Read (int n) : inL (size (n)), inR (size (n)), outL (size (n)), outR (size (n)) {}
        static size_t size (int n) { return static_cast<size_t> (n); }
        std::vector<float> inL, inR, outL, outR;
    };
}

TEST_CASE ("Insert tap records only while an editor reads it", "[dsp][insertTap]")
{
    InsertTap tap;
    pass (tap, 256, 0.5f);
    CHECK (tap.position() == 0);          // nobody has asked
    CHECK_FALSE (tap.isLeased());

    Read r (512);
    CHECK (tap.readLatest (512, r.inL.data(), r.inR.data(), r.outL.data(), r.outR.data()) == 0);
    CHECK (std::all_of (r.outL.begin(), r.outL.end(), [] (float v) { return v == 0.0f; }));
    CHECK (tap.isLeased());

    pass (tap, 256, 0.25f);
    CHECK (tap.position() == 256);
    CHECK (tap.readLatest (512, r.inL.data(), r.inR.data(), r.outL.data(), r.outR.data()) == 256);
    CHECK (r.inL[255] == 0.0f);           // right-aligned, silent in front
    CHECK (r.inL[256] == 0.25f);
    CHECK (r.inR[511] == -0.25f);
    CHECK (r.outL[511] == 0.5f);
    CHECK (r.outR[511] == -0.5f);

    // The editor closes: the lease runs out by itself and recording stops.
    for (int done = 0; done <= InsertTap::leaseSamples; done += 4096)
        pass (tap, 4096, 0.1f);
    CHECK_FALSE (tap.isLeased());
    const auto stopped = tap.position();
    pass (tap, 4096, 0.1f);
    CHECK (tap.position() == stopped);

    // Opened again: the sound from before the pause must not come back.
    (void) tap.readLatest (512, r.inL.data(), nullptr, nullptr, nullptr);
    pass (tap, 128, 0.75f);
    CHECK (tap.readLatest (512, r.inL.data(), r.inR.data(), r.outL.data(), r.outR.data()) == 128);
    CHECK (r.inL[383] == 0.0f);
    CHECK (r.inL[384] == 0.75f);
}

TEST_CASE ("Insert tap hands over each sample once, and the newest when a reader falls behind", "[dsp][insertTap]")
{
    InsertTap tap;
    std::int64_t from = 0;
    Read r (InsertTap::maxRead);
    const auto read = [&] { return tap.read (from, InsertTap::maxRead, r.inL.data(), r.inR.data(), r.outL.data(), r.outR.data()); };
    CHECK (read() == 0);

    pass (tap, 300, 0.1f);
    pass (tap, 200, 0.2f);
    CHECK (read() == 500);
    CHECK (r.inL[299] == 0.1f);
    CHECK (r.inL[300] == 0.2f);
    CHECK (read() == 0);

    pass (tap, 64, 0.3f);
    CHECK (read() == 64);
    CHECK (r.outL[0] == 0.6f);

    // Far more than the ring holds, across its end.
    for (int i = 0; i < 20; ++i)
        pass (tap, 4096, 0.01f * static_cast<float> (i));
    CHECK (read() == InsertTap::maxRead);
    CHECK (r.inL.back() == 0.01f * 19.0f);
    CHECK (from == tap.position());

    // A block longer than the tap records is skipped whole, never half written.
    const auto before = tap.position();
    pass (tap, 16384, 0.9f);
    CHECK (tap.position() == before);
}
