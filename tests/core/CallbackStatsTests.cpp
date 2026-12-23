// Audio callback timing (ADR-0214): whose fault a break in the sound is.
#include <ms/core/CallbackStats.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numeric>

using ms::core::CallbackStats;
using Catch::Approx;

namespace
{
    // 480 samples at 48 kHz: one buffer lasts exactly 10 ms.
    struct Clock
    {
        CallbackStats stats;
        double now = 1000.0;

        Clock() { stats.prepare (48000.0); }

        /** One callback that works for `workMs`; the next starts `gapMs` after this one started. */
        void callback (double workMs, double gapMs = 10.0)
        {
            stats.begin (now);
            stats.end (now + workMs, 480);
            now += gapMs;
        }
    };
}

TEST_CASE ("Callback stats: average, p99 and maximum", "[core][callbackstats]")
{
    Clock c;
    CHECK (c.stats.read().callbacks == 0);
    CHECK (c.stats.read().p99Load == 0.0);

    for (int i = 0; i < 990; ++i)
        c.callback (2.05);
    for (int i = 0; i < 10; ++i)
        c.callback (8.05);

    const auto r = c.stats.read();
    CHECK (r.callbacks == 1000);
    CHECK (r.averageLoad == Approx (0.211).margin (0.001));
    CHECK (r.p99Load == Approx (0.21).margin (0.001));   // the rare slow ones are past the 99th percentile
    CHECK (r.maxLoad == Approx (0.805).margin (0.001));
    CHECK (r.missed == 0);
    CHECK (r.late == 0);
    CHECK (std::accumulate (r.histogram.begin(), r.histogram.end(), std::uint64_t { 0 }) == 1000);
    CHECK (r.histogram[20] == 990);
    CHECK (r.histogram[80] == 10);

    c.callback (8.05);   // one more slow one moves the 99th percentile into them
    CHECK (c.stats.read().p99Load > 0.8);
}

TEST_CASE ("Callback stats: a slow engine counts as missed, not as a late driver", "[core][callbackstats]")
{
    Clock c;
    c.callback (2.0);
    c.callback (25.0, 25.0);   // the app overran, so the next callback cannot start on time
    c.callback (2.0);
    const auto r = c.stats.read();
    CHECK (r.missed == 1);
    CHECK (r.late == 0);
    CHECK (r.maxLoad == Approx (2.5));
    CHECK (r.histogram.back() == 1);
}

TEST_CASE ("Callback stats: a late driver counts as late, not as a slow engine", "[core][callbackstats]")
{
    Clock c;
    c.callback (2.0);
    c.callback (2.0, 14.0);   // 4 ms late: ordinary jitter, under half a buffer
    c.callback (2.0, 30.0);   // 20 ms late
    c.callback (2.0);
    const auto r = c.stats.read();
    CHECK (r.missed == 0);
    CHECK (r.late == 1);
    CHECK (r.worstDelayMs == Approx (20.0));
}

TEST_CASE ("Callback stats: reset and reopening start again without a false late callback", "[core][callbackstats]")
{
    Clock c;
    c.callback (12.0, 12.0);
    c.stats.requestReset();
    c.callback (1.0);
    auto r = c.stats.read();
    CHECK (r.callbacks == 1);
    CHECK (r.missed == 0);
    CHECK (r.maxLoad == Approx (0.1));

    c.now += 5000.0;   // the device was closed for five seconds
    c.stats.prepare (48000.0);
    c.callback (1.0);
    r = c.stats.read();
    CHECK (r.callbacks == 1);
    CHECK (r.late == 0);
}
