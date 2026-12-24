#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrClarAir.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <functional>
#include <limits>
#include <numbers>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace ms::dsp::mrClarAir;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double pi = std::numbers::pi;
    using Samples = std::vector<float>;
    struct Stereo { Samples l, r; };

    Lane make (Contour c, float contourDb, Shine s, float shineDb)
    {
        Lane l;
        l.contour = c;
        l.contourCut = contourDb < 0.0f;
        l.contourDb = std::fabs (contourDb);
        l.shine = s;
        l.shineDb = shineDb;
        return l;
    }

    Settings both (const Lane& l) { Settings s; s.lanes = { l, l }; return s; }

    Stereo render (Stereo x, const Settings& s, double sr = 48000.0, int block = 512)
    {
        Engine e;
        e.prepare (sr);
        const auto n = static_cast<int> (x.l.size());
        for (int i = 0; i < n; i += block)
            e.process (x.l.data() + i, x.r.data() + i, std::min (block, n - i), s);
        return x;
    }

    Samples noise (int n, float gain, unsigned seed = 7)
    {
        std::mt19937 rng (seed);
        std::normal_distribution<float> d (0.0f, gain);
        Samples v (static_cast<size_t> (n));
        for (auto& s : v) s = d (rng);
        return v;
    }

    Samples sine (int n, double hz, double sr, double amp)
    {
        Samples v (static_cast<size_t> (n));
        for (size_t i = 0; i < v.size(); ++i)
            v[i] = static_cast<float> (amp * std::sin (2.0 * pi * hz * static_cast<double> (i) / sr));
        return v;
    }

    /** What the audio path does to a click, measured at `hz`. */
    double measuredDb (const Settings& s, double hz, double sr)
    {
        Samples x (16384, 0.0f);
        x[0] = 0.5f;
        const auto y = render ({ x, x }, s, sr).l;
        std::complex<double> sum;
        for (size_t i = 0; i < y.size(); ++i)
            sum += static_cast<double> (y[i]) * std::polar (1.0, -2.0 * pi * hz / sr * static_cast<double> (i));
        return 20.0 * std::log10 (std::abs (sum) / 0.5);
    }

    float largestStep (const Samples& v)
    {
        float m = 0.0f;
        for (size_t i = 1; i < v.size(); ++i)
            m = std::max (m, std::fabs (v[i] - v[i - 1]));
        return m;
    }
}

TEST_CASE ("Mr ClarAir: neutral settings return the input bit for bit, in every mode", "[mrclarair]")
{
    const Stereo x { noise (9000, 0.2f, 1), noise (9000, 0.2f, 2) };
    for (const auto mode : { Mode::stereo, Mode::dualMono, Mode::midSide })
    {
        Settings s;
        s.mode = mode;
        CHECK (render (x, s).l == x.l);
        CHECK (render (x, s).r == x.r);
        // Bands with a stored amount that are Out are just as neutral.
        s = both (make (Contour::out, 12.0f, Shine::breath, 9.0f));
        s.mode = mode;
        s.lanes[0].shineIn = s.lanes[1].shineIn = false;
        CHECK (render (x, s).l == x.l);
        CHECK (render (x, s).r == x.r);
    }
}

TEST_CASE ("Mr ClarAir: Input and Output are plain gains", "[mrclarair]")
{
    const Stereo x { sine (9000, 997.0, 48000.0, 0.1), sine (9000, 997.0, 48000.0, 0.1) };
    for (const float db : { -12.0f, -3.5f, 6.0f, 12.0f })
        for (const bool input : { true, false })
        {
            Settings s;
            (input ? s.inputDb : s.outputDb) = db;
            const auto y = render (x, s).l;
            const auto gain = std::pow (10.0, db / 20.0);
            double worst = 0.0;
            for (size_t i = 0; i < y.size(); ++i)
                worst = std::max (worst, std::fabs (y[i] - gain * x.l[i]));
            CHECK (worst < 1.0e-6);
        }
}

TEST_CASE ("Mr ClarAir: the graph is what the sound does, for every shape and rate", "[mrclarair]")
{
    for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        for (const auto c : { Contour::broad, Contour::upper })
            for (const auto sh : { Shine::crisp, Shine::bright, Shine::glass, Shine::breath })
                for (const auto& [contourDb, shineDb] : std::initializer_list<std::pair<float, float>> { { -7.0f, 12.0f }, { 2.4f, 3.6f }, { 15.0f, 12.0f }, { -2.2f, 0.0f } })
                {
                    const auto lane = make (c, contourDb, sh, shineDb);
                    for (const double hz : { 200.0, 1000.0, 5000.0, 8000.0, 12000.0, 16000.0, 20000.0 })
                    {
                        INFO (sr << " Hz rate, contour " << static_cast<int> (c) << ' ' << contourDb << ", shine " << static_cast<int> (sh) << ' ' << shineDb << " at " << hz);
                        CHECK_THAT (measuredDb (both (lane), hz, sr), WithinAbs (responseAt (lane, hz, sr).sumDb, 0.02));
                    }
                }
}

TEST_CASE ("Mr ClarAir: filters stay stable, keep the lows and sound alike at every rate", "[mrclarair]")
{
    for (const auto sh : { Shine::crisp, Shine::bright, Shine::glass, Shine::breath })
        for (int step = 0; step <= 24; ++step)
        {
            const auto db = 0.5 * step;
            const auto reference = make (Contour::out, 0.0f, sh, static_cast<float> (db));
            for (const double sr : { 8000.0, 22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
            {
                INFO (static_cast<int> (sh) << ' ' << db << " dB at " << sr);
                const auto c = shineShelf (sh, db, sr);
                REQUIRE (std::isfinite (c.c0 + c.c1 + c.c2 + c.a1 + c.a2));
                CHECK (std::fabs (c.a2) < 1.0);
                CHECK (std::fabs (c.a1) < 1.0 + c.a2);
                CHECK (std::abs (c.at (0.0)) < 1.0e-9);
                if (sr >= 44100.0)
                    for (const double hz : { 5000.0, 8000.0, 12000.0, 16000.0 })
                        CHECK_THAT (responseAt (reference, hz, sr).sumDb, WithinAbs (responseAt (reference, hz, 192000.0).sumDb, 0.3));
            }
        }
    for (const auto ct : { Contour::broad, Contour::upper })
        for (int step = -14; step <= 30; ++step)
            for (const double sr : { 8000.0, 44100.0, 192000.0 })
            {
                const auto c = contourShelf (ct, 0.5 * step, sr);
                REQUIRE (std::isfinite (c.c0 + c.c1 + c.a1));
                CHECK (std::fabs (c.a1) < 1.0);
            }
}

TEST_CASE ("Mr ClarAir: the four Shine shapes differ in shape, not only in amount", "[mrclarair]")
{
    // Match each pair at 20 kHz, then compare lower down.
    const auto at = [] (Shine s, float db, double hz) { return responseAt (make (Contour::out, 0.0f, s, db), hz, 48000.0).sumDb; };
    constexpr std::array<Shine, 4> all { Shine::crisp, Shine::bright, Shine::glass, Shine::breath };
    const auto target = at (Shine::breath, 6.0f, 20000.0);
    double last = 99.0;
    for (const auto s : all)
    {
        float amount = 0.0f;
        while (amount < 12.0f && at (s, amount, 20000.0) < target)
            amount += 0.02f;
        const auto shoulder = at (s, amount, 8000.0);
        INFO (static_cast<int> (s) << " needs " << amount << " dB and gives " << shoulder << " dB at 8 kHz");
        CHECK (shoulder < last - 0.4);
        CHECK (shoulder > 0.3);
        last = shoulder;
    }
}

TEST_CASE ("Mr ClarAir: the two bands together never cut a notch", "[mrclarair]")
{
    for (const auto c : { Contour::broad, Contour::upper })
        for (const auto sh : { Shine::crisp, Shine::bright, Shine::glass, Shine::breath })
            for (const float contourDb : { -7.0f, -3.0f, 0.0f, 4.0f, 15.0f })
                for (const float shineDb : { 3.0f, 12.0f })
                    for (double hz = 20.0; hz < 20000.0; hz *= 1.12)
                    {
                        const auto r = responseAt (make (c, contourDb, sh, shineDb), hz, 48000.0);
                        INFO (static_cast<int> (c) << ' ' << contourDb << " + " << static_cast<int> (sh) << ' ' << shineDb << " at " << hz);
                        CHECK (r.sumDb > r.contourDb - 0.75);
                    }
}

TEST_CASE ("Mr ClarAir: Cut stops at 7 dB and keeps the stored amount", "[mrclarair]")
{
    auto l = make (Contour::upper, 10.0f, Shine::bright, 0.0f);
    CHECK (l.playedContourDb() == 10.0f);
    l.contourCut = true;
    CHECK (l.playedContourDb() == -7.0f);
    CHECK (l.contourDb == 10.0f);
    l.contour = Contour::out;
    CHECK (l.playedContourDb() == 0.0f);
    l.contourDb = std::numeric_limits<float>::quiet_NaN();
    l.contour = Contour::upper;
    CHECK (l.playedContourDb() == 0.0f);
}

TEST_CASE ("Mr ClarAir: modes send each lane where they say", "[mrclarair]")
{
    const auto a = noise (12000, 0.1f, 3), b = noise (12000, 0.1f, 4);
    const Samples silent (12000, 0.0f);
    const auto one = make (Contour::upper, 3.0f, Shine::bright, 4.0f), two = make (Contour::broad, -4.0f, Shine::breath, 6.0f);
    Settings s;
    s.lanes = { one, two };

    // Stereo ignores the second lane and never leaks across.
    auto y = render ({ a, silent }, s);
    CHECK (y.r == silent);
    CHECK (y.l == render ({ a, a }, both (one)).l);
    CHECK (render ({ silent, a }, s).l == silent);

    s.mode = Mode::dualMono;
    y = render ({ a, b }, s);
    CHECK (y.l == render ({ a, a }, both (one)).l);
    CHECK (y.r == render ({ b, b }, both (two)).r);

    // Mid-Side with only the side changed: a centred sound comes back untouched.
    s.mode = Mode::midSide;
    s.lanes[0] = {};
    y = render ({ a, a }, s);
    CHECK (y.l == a);
    CHECK (y.r == a);
    // Equal lanes are the same as Stereo.
    s.lanes = { one, one };
    y = render ({ a, b }, s);
    const auto z = render ({ a, b }, both (one));
    double worst = 0.0;
    for (size_t i = 0; i < a.size(); ++i)
        worst = std::max ({ worst, static_cast<double> (std::fabs (y.l[i] - z.l[i])), static_cast<double> (std::fabs (y.r[i] - z.r[i])) });
    CHECK (worst < 1.0e-6);

    // Mono plays the first lane.
    s.lanes = { one, two };
    s.mode = Mode::dualMono;
    Engine e;
    e.prepare (48000.0);
    auto m = a;
    e.process (m.data(), nullptr, static_cast<int> (m.size()), s);
    CHECK (m == render ({ a, a }, both (one)).l);
}

TEST_CASE ("Mr ClarAir: the block size never changes the sound, even while settings move", "[mrclarair]")
{
    const Stereo x { noise (24000, 0.1f, 5), noise (24000, 0.1f, 6) };
    const auto play = [&] (int block)
    {
        auto y = x;
        Engine e;
        e.prepare (44100.0);
        auto s = both (make (Contour::upper, 2.0f, Shine::bright, 3.0f));
        for (int section = 0; section < 4; ++section)
        {
            if (section == 1) { s.lanes[0].contourDb = 9.0f; s.outputDb = -4.0f; }
            if (section == 2) { s.lanes[0].shine = Shine::breath; s.mode = Mode::midSide; }
            if (section == 3) { s.lanes[0].contourCut = true; s.lanes[1].shineIn = false; }
            for (int i = section * 6000; i < (section + 1) * 6000; i += block)
            {
                const auto n = std::min (block, (section + 1) * 6000 - i);
                e.process (y.l.data() + i, y.r.data() + i, n, s);
            }
        }
        return y;
    };
    const auto reference = play (512);
    for (const int block : { 1, 63, 128, 511, 2048 })
    {
        INFO (block);
        const auto y = play (block);
        CHECK (y.l == reference.l);
        CHECK (y.r == reference.r);
    }
}

TEST_CASE ("Mr ClarAir: no switch clicks, and each one arrives", "[mrclarair]")
{
    const auto tone = sine (48000, 220.0, 48000.0, 0.5);
    const auto start = both (make (Contour::broad, 12.0f, Shine::crisp, 12.0f));
    const auto check = [&] (const char* what, const std::function<void (Settings&)>& change)
    {
        INFO (what);
        auto after = start;
        change (after);
        auto y = Stereo { tone, tone };
        Engine e;
        e.prepare (48000.0);
        e.process (y.l.data(), y.r.data(), 24000, start);
        e.process (y.l.data() + 24000, y.r.data() + 24000, 24000, after);
        // A click is a jump the steady sound does not have before or after.
        const Samples before (y.l.begin() + 12000, y.l.begin() + 24000), change_ (y.l.begin() + 23990, y.l.begin() + 30000), end (y.l.begin() + 36000, y.l.end());
        CHECK (largestStep (change_) < 1.1f * std::max (largestStep (before), largestStep (end)));
        const auto settled = render ({ tone, tone }, after);
        double worst = 0.0;
        for (size_t i = 40000; i < tone.size(); ++i)
            worst = std::max (worst, static_cast<double> (std::fabs (y.l[i] - settled.l[i])));
        CHECK (worst < 1.0e-5);
    };
    check ("cut", [] (Settings& s) { s.lanes[0].contourCut = true; });
    check ("contour shape", [] (Settings& s) { s.lanes[0].contour = Contour::upper; });
    check ("contour out", [] (Settings& s) { s.lanes[0].contour = Contour::out; });
    check ("shine shape", [] (Settings& s) { s.lanes[0].shine = Shine::breath; });
    check ("shine out", [] (Settings& s) { s.lanes[0].shineIn = false; });
    check ("mode", [] (Settings& s) { s.mode = Mode::midSide; s.lanes[0].contourDb = 0.0f; });
    check ("everything", [] (Settings& s) { s = {}; });
}

TEST_CASE ("Mr ClarAir: bad samples, silence and extreme settings stay finite", "[mrclarair]")
{
    auto s = both (make (Contour::broad, 15.0f, Shine::breath, 12.0f));
    s.inputDb = s.outputDb = 12.0f;
    for (const double sr : { 44100.0, 192000.0 })
    {
        Engine e;
        e.prepare (sr);
        auto x = noise (4096, 1.0f);
        x[10] = std::numeric_limits<float>::quiet_NaN();
        x[20] = std::numeric_limits<float>::infinity();
        auto r = x;
        e.process (x.data(), r.data(), 4096, s);
        CHECK (std::all_of (x.begin(), x.end(), [] (float v) { return std::isfinite (v); }));
        Samples quiet (static_cast<size_t> (sr), 0.0f), q2 = quiet;
        e.process (quiet.data(), q2.data(), static_cast<int> (quiet.size()), s);
        CHECK (quiet.back() == 0.0f);
    }
    std::array<float, paramCount> bad;
    bad.fill (std::numeric_limits<float>::quiet_NaN());
    const auto x = noise (2000, 0.1f);
    const auto y = render ({ x, x }, settingsFrom (bad));
    CHECK (std::all_of (y.l.begin(), y.l.end(), [] (float v) { return std::isfinite (v); }));
}

TEST_CASE ("Mr ClarAir: registered with permanent ids and no delay", "[mrclarair]")
{
    using namespace ms::dsp;
    CHECK (std::string (toString (EffectType::mrClarAir)) == "mrClarAir");
    CHECK (std::string (displayName (EffectType::mrClarAir)) == "Mr ClarAir");
    for (const char* id : { "mrClarAir", "mr_clar_air", "native:mr_clar_air" })
        CHECK (effectTypeFromString (id) == EffectType::mrClarAir);
    CHECK_FALSE (supportsSidechain (EffectType::mrClarAir));
    const auto& list = paramSpecs (EffectType::mrClarAir);
    constexpr std::array<const char*, paramCount> ids { "inputDb", "outputDb", "mode", "contourShape1", "contourCut1", "contourDb1", "shineIn1", "shineShape1", "shineDb1",
                                                        "contourShape2", "contourCut2", "contourDb2", "shineIn2", "shineShape2", "shineDb2" };
    REQUIRE (list.size() == paramCount);
    for (size_t i = 0; i < ids.size(); ++i)
        CHECK (std::string (list[i].id) == ids[i]);

    auto fx = createEffect (EffectType::mrClarAir);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 0);
    const auto x = noise (4096, 0.2f);
    auto l = x, r = x;
    fx->process (l.data(), r.data(), 4096, nullptr, nullptr, 120.0);
    CHECK (l == x);
}

TEST_CASE ("Mr ClarAir: levels are read after each trim, VU ignores phase, and clip latches", "[mrclarair]")
{
    using namespace ms::dsp;
    auto fx = createEffect (EffectType::mrClarAir);
    fx->prepare (48000.0, 512);
    fx->setParam (inputIndex, 3.0f);
    fx->setParam (outputIndex, -9.0f);
    const auto run = [&] (double amp, double seconds = 1.0, float side = -1.0f)
    {
        auto l = sine (static_cast<int> (48000 * seconds), 1000.0, 48000.0, amp), r = l;
        for (auto& v : r) v *= side;
        for (int i = 0; i + 512 <= static_cast<int> (l.size()); i += 512)
            fx->process (l.data() + i, r.data() + i, 512, nullptr, nullptr, 120.0);
        return readTelemetry (*fx);
    };
    auto t = run (0.25);   // -12.04 dBFS, one side inverted
    for (const size_t c : { 0u, 1u })
    {
        CHECK_THAT (t.inputPeakDb[c], WithinAbs (-9.04, 0.1));
        CHECK_THAT (t.outputPeakDb[c], WithinAbs (-18.04, 0.1));
    }
    CHECK_THAT (t.vuDb, WithinAbs (-18.04, 0.1));   // reads 0 VU at a -18 reference
    CHECK_FALSE (t.inputClipped);
    fx->reset();
    CHECK_THAT (run (0.25, 0.3).vuDb, WithinAbs (-18.04, 0.25));   // 99 % in 300 ms

    t = run (0.8);   // over after Input, under after Output
    CHECK (t.inputClipped);
    CHECK_FALSE (t.outputClipped);
    CHECK (run (0.1).inputClipped);
    resetClip (*fx);
    CHECK_FALSE (readTelemetry (*fx).inputClipped);
    fx->setParam (outputIndex, 6.0f);
    CHECK (run (0.8).outputClipped);
}

TEST_CASE ("Mr ClarAir: 30 presets with their own ids, both lanes complete", "[mrclarair][presets]")
{
    using namespace ms::dsp;
    const auto& bank = builtInPresets (EffectType::mrClarAir);
    REQUIRE (bank.size() == 30);
    CHECK (bank.front().id == "mrClarAirI00");
    std::set<std::string> names;
    for (const auto& p : bank)
    {
        INFO (p.id);
        CHECK (names.insert (std::string (p.name)).second);
        const auto v = valuesFor (EffectType::mrClarAir, p);
        REQUIRE (v.size() == paramCount);
        std::array<float, paramCount> a {};
        std::copy (v.begin(), v.end(), a.begin());
        const auto s = settingsFrom (a);
        CHECK (s.inputDb == 0.0f);
        CHECK (std::fabs (s.outputDb) <= 1.5f);
        for (const auto& l : s.lanes)
        {
            CHECK (std::fabs (l.playedContourDb()) == l.contourDb);
            CHECK (l.shineIn);
            CHECK (l.contourDb <= 4.0f);
            CHECK (l.shineDb <= 5.0f);
        }
        if (s.mode == Mode::stereo)   // the second lane starts equal, so changing mode does not change the sound
            CHECK ((s.lanes[0].contourDb == s.lanes[1].contourDb && s.lanes[0].shineDb == s.lanes[1].shineDb && s.lanes[0].shine == s.lanes[1].shine));
        CHECK_FALSE (p.description.empty());
    }
}
