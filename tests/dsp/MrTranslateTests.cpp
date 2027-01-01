#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/ControlRoom.h>
#include <ms/dsp/TranslateMonitor.h>
#include <ms/dsp/TranslateProfiles.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    double measureSteadySineGainDb (const ms::dsp::TranslateProfile& profile, double freqHz, double sampleRate)
    {
        ms::dsp::TranslateMonitor mon;
        mon.prepare (sampleRate, 512);
        ms::dsp::TranslateControlState st;
        st.open = true;
        st.active = true;
        st.source = ms::dsp::TranslateSource::mix;
        st.profile = profile;
        st.profile.matchLevels = false;
        st.profile.levelDb = 0.0f;
        mon.setControlState (st);

        // Settle crossfade + filter transient for 0.25 s, then measure RMS over 0.15 s.
        const int settleFrames = static_cast<int> (sampleRate * 0.25);
        const int measureFrames = static_cast<int> (sampleRate * 0.15);
        const int totalFrames = settleFrames + measureFrames;

        std::vector<float> l (512, 0.0f), r (512, 0.0f);
        ms::dsp::TranslateBlockSpan span {};
        ms::dsp::TranslateBlockContext ctx {};
        ctx.spans = &span;
        ctx.numSpans = 1;

        double inPow = 0.0;
        double outPow = 0.0;
        int pos = 0;
        while (pos < totalFrames)
        {
            const int n = std::min (512, totalFrames - pos);
            for (int i = 0; i < n; ++i)
            {
                const float s = 0.5f * static_cast<float> (std::sin (2.0 * kPi * freqHz * static_cast<double> (pos + i) / sampleRate));
                l[static_cast<std::size_t> (i)] = s;
                r[static_cast<std::size_t> (i)] = s;
            }
            span = { 0, n, static_cast<double> (pos) / sampleRate, true };
            mon.processMonitorBlock (l.data(), r.data(), n, ctx, false);

            for (int i = 0; i < n; ++i)
            {
                if (pos + i >= settleFrames)
                {
                    const double sIn = 0.5 * std::sin (2.0 * kPi * freqHz * static_cast<double> (pos + i) / sampleRate);
                    inPow += sIn * sIn;
                    outPow += static_cast<double> (l[static_cast<std::size_t> (i)]) * l[static_cast<std::size_t> (i)];
                }
            }
            pos += n;
        }
        return 10.0 * std::log10 (std::max (outPow, 1.0e-18) / std::max (inPow, 1.0e-18));
    }
}

TEST_CASE ("Mr Translate factory presets match exact v5.1 specification table", "[dsp][translate][dsp01]")
{
    static_assert (sizeof (ms::dsp::TranslateMonitor) < 4096,
                   "Keep TranslateMonitor compact on the stack so Studio fits inside Windows' 1 MB thread stack.");
    const auto& presets = ms::dsp::translateFactoryPresets();
    REQUIRE (presets.size() == 8u);

    // First 6 are the primary device tiles in canonical order.
    CHECK (std::string (presets[0].key) == "full_range");
    CHECK (std::string (presets[1].key) == "phone");
    CHECK (std::string (presets[2].key) == "laptop");
    CHECK (std::string (presets[3].key) == "mono_radio");
    CHECK (std::string (presets[4].key) == "earbuds");
    CHECK (std::string (presets[5].key) == "car");
    CHECK (std::string (presets[6].key) == "small_phone");
    CHECK (std::string (presets[7].key) == "mono_compat");

    for (std::size_t i = 0; i < 6; ++i)
        CHECK (presets[i].isPrimaryTile);
    CHECK_FALSE (presets[6].isPrimaryTile);
    CHECK_FALSE (presets[7].isPrimaryTile);

    // Exact Phone parameters
    const auto& phone = presets[1].profile;
    CHECK (phone.lowCutHz == Catch::Approx (280.0f));
    CHECK (phone.highCutHz == Catch::Approx (9200.0f));
    CHECK (phone.widthPct == Catch::Approx (100.0f));
    CHECK (phone.mono == true);
    CHECK (phone.bassDb == Catch::Approx (-5.0f));
    CHECK (phone.presenceDb == Catch::Approx (3.5f));
    CHECK (phone.airDb == Catch::Approx (-1.5f));
    CHECK (phone.levelDb == Catch::Approx (0.0f));
    CHECK (phone.matchLevels == true);

    // Exact Laptop & Car & Small phone & Mono compatibility
    CHECK (presets[2].profile.lowCutHz == Catch::Approx (145.0f));
    CHECK (presets[2].profile.highCutHz == Catch::Approx (13800.0f));
    CHECK (presets[2].profile.widthPct == Catch::Approx (55.0f));
    CHECK (presets[5].profile.widthPct == Catch::Approx (84.0f));
    CHECK (presets[6].profile.lowCutHz == Catch::Approx (410.0f));
    CHECK (presets[6].profile.highCutHz == Catch::Approx (7100.0f));
    CHECK (presets[7].profile.mono == true);
    CHECK (presets[7].profile.lowCutHz == Catch::Approx (20.0f));
    CHECK (presets[7].profile.highCutHz == Catch::Approx (20000.0f));

    // Sanitization clamps out-of-range & non-finite values cleanly
    ms::dsp::TranslateProfile bad;
    bad.lowCutHz = std::numeric_limits<float>::quiet_NaN();
    bad.highCutHz = 500.0f;
    bad.widthPct = 300.0f;
    bad.bassDb = 99.0f;
    bad.presenceDb = -99.0f;
    bad.airDb = std::numeric_limits<float>::infinity();
    bad.levelDb = 24.0f;
    const auto clean = ms::dsp::sanitizeTranslateProfile (bad);
    CHECK (clean.lowCutHz == Catch::Approx (20.0f));
    CHECK (clean.highCutHz == Catch::Approx (3000.0f));
    CHECK (clean.widthPct == Catch::Approx (150.0f));
    CHECK (clean.bassDb == Catch::Approx (12.0f));
    CHECK (clean.presenceDb == Catch::Approx (-9.0f));
    CHECK (clean.airDb == Catch::Approx (0.0f));
    CHECK (clean.levelDb == Catch::Approx (6.0f));
}

TEST_CASE ("Mr Translate filter audio transfer matches plotted response within 0.25 dB across sample rates", "[dsp][translate][dsp02]")
{
    const auto& phone = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
    const auto& car = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::car).profile;

    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (double f : { 120.0, 400.0, 1000.0, 2400.0, 7400.0, 12000.0 })
        {
            const double predictedPhone = ms::dsp::evaluateTranslateResponseDb (phone, f, sr);
            const double measuredPhone = measureSteadySineGainDb (phone, f, sr);
            CHECK (std::abs (measuredPhone - predictedPhone) < 0.25);

            const double predictedCar = ms::dsp::evaluateTranslateResponseDb (car, f, sr);
            const double measuredCar = measureSteadySineGainDb (car, f, sr);
            CHECK (std::abs (measuredCar - predictedCar) < 0.25);
        }
    }
}

TEST_CASE ("Mr Translate pre-fold stereo correlation handles identical, inverted, and silent sources honestly", "[dsp][translate][dsp04]")
{
    ms::dsp::TranslateMonitor mon;
    mon.prepare (48000.0, 512);
    ms::dsp::TranslateControlState st;
    st.open = true;
    st.active = true;
    st.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile; // Mono = ON!
    mon.setControlState (st);

    std::vector<float> l (512), r (512);
    ms::dsp::TranslateBlockSpan span { 0, 512, 0.0, true };
    ms::dsp::TranslateBlockContext ctx { &span, 1, 0u, false, ms::dsp::TranslateSafetyReason::none };

    // 1. Identical stereo L == R -> correlation near +1.00
    for (int blk = 0; blk < 40; ++blk)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.25f * std::sin (static_cast<float> (2.0 * kPi * 440.0 * (blk * 512 + i) / 48000.0));
            l[static_cast<std::size_t> (i)] = s;
            r[static_cast<std::size_t> (i)] = s;
        }
        mon.processMonitorBlock (l.data(), r.data(), 512, ctx, false);
    }
    auto t1 = mon.telemetry();
    CHECK (t1.correlationValid);
    CHECK (t1.sourceCorrelation > 0.98f);

    // 2. Inverted polarity L == -R -> pre-fold correlation near -1.00 EVEN THOUGH Phone folds to mono!
    for (int blk = 0; blk < 60; ++blk)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.25f * std::sin (static_cast<float> (2.0 * kPi * 440.0 * (blk * 512 + i) / 48000.0));
            l[static_cast<std::size_t> (i)] = s;
            r[static_cast<std::size_t> (i)] = -s;
        }
        mon.processMonitorBlock (l.data(), r.data(), 512, ctx, false);
    }
    auto t2 = mon.telemetry();
    CHECK (t2.correlationValid);
    CHECK (t2.sourceCorrelation < -0.95f);

    // 3. Silence -> correlationValid MUST become false (never fake +1.00)
    for (int blk = 0; blk < 120; ++blk)
    {
        std::fill (l.begin(), l.end(), 0.0f);
        std::fill (r.begin(), r.end(), 0.0f);
        mon.processMonitorBlock (l.data(), r.data(), 512, ctx, false);
    }
    auto t3 = mon.telemetry();
    CHECK_FALSE (t3.correlationValid);
}

TEST_CASE ("Mr Translate Match levels clamps to +/-12 dB and holds through quiet gaps", "[dsp][translate][dsp05]")
{
    ms::dsp::TranslateMonitor mon;
    mon.prepare (48000.0, 512);
    ms::dsp::TranslateControlState st;
    st.open = true;
    st.active = true;
    st.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::smallPhone).profile;
    st.profile.matchLevels = true;
    mon.setControlState (st);

    std::vector<float> l (512), r (512);
    ms::dsp::TranslateBlockSpan span { 0, 512, 0.0, true };
    ms::dsp::TranslateBlockContext ctx { &span, 1, 0u, false, ms::dsp::TranslateSafetyReason::none };

    // Drive sub-heavy 80 Hz tone heavily attenuated by 410 Hz HPF -> Match trim should clamp <= +12 dB.
    for (int blk = 0; blk < 80; ++blk)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.3f * std::sin (static_cast<float> (2.0 * kPi * 80.0 * (blk * 512 + i) / 48000.0));
            l[static_cast<std::size_t> (i)] = s;
            r[static_cast<std::size_t> (i)] = s;
        }
        mon.processMonitorBlock (l.data(), r.data(), 512, ctx, false);
    }
    const float trimBeforeGap = mon.telemetry().matchTrimDb;
    CHECK (trimBeforeGap > 6.0f);
    CHECK (trimBeforeGap <= 12.01f);

    // Quiet gap below -70 dB -> Match trim holds steady rather than chasing noise/zero.
    for (int blk = 0; blk < 15; ++blk)
    {
        std::fill (l.begin(), l.end(), 1.0e-5f);
        std::fill (r.begin(), r.end(), 1.0e-5f);
        mon.processMonitorBlock (l.data(), r.data(), 512, ctx, false);
    }
    const float trimAfterGap = mon.telemetry().matchTrimDb;
    CHECK (std::abs (trimAfterGap - trimBeforeGap) < 1.5f);
}

TEST_CASE ("Mr Translate complementary crossfade avoids midpoint boost and stays bit-exact when bypassed", "[dsp][translate][dsp06]")
{
    ms::dsp::TranslateMonitor mon;
    mon.prepare (48000.0, 256);

    // 1. Bypassed (open=true, active=false, source=Mix) -> bit-exact passthrough
    ms::dsp::TranslateControlState st;
    st.open = true;
    st.active = false;
    st.source = ms::dsp::TranslateSource::mix;
    st.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
    st.profile.levelDb = -12.0f; // custom Level MUST be bypassed when Active is OFF
    mon.setControlState (st);

    std::vector<float> origL (256), origR (256);
    for (int i = 0; i < 256; ++i)
    {
        origL[static_cast<std::size_t> (i)] = 0.4f * std::sin (static_cast<float> (2.0 * kPi * 1000.0 * i / 48000.0));
        origR[static_cast<std::size_t> (i)] = 0.3f * std::cos (static_cast<float> (2.0 * kPi * 700.0 * i / 48000.0));
    }
    auto l = origL, r = origR;
    ms::dsp::TranslateBlockSpan span { 0, 256, 0.0, true };
    ms::dsp::TranslateBlockContext ctx { &span, 1, 0u, false, ms::dsp::TranslateSafetyReason::none };
    const bool modified = mon.processMonitorBlock (l.data(), r.data(), 256, ctx, false);
    CHECK_FALSE (modified);
    CHECK (l == origL);
    CHECK (r == origR);

    // 2. Engage Full range unity -> complementary ramp has zero correlated midpoint boost!
    st.active = true;
    st.profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::fullRange).profile;
    st.profile.matchLevels = false;
    st.profile.levelDb = 0.0f;
    mon.setControlState (st);

    float maxPeak = 0.0f;
    for (int blk = 0; blk < 10; ++blk)
    {
        std::fill (l.begin(), l.end(), 0.5f);
        std::fill (r.begin(), r.end(), 0.5f);
        mon.processMonitorBlock (l.data(), r.data(), 256, ctx, false);
        for (float v : l)
        {
            CHECK (std::isfinite (v));
            maxPeak = std::max (maxPeak, std::abs (v));
        }
    }
    CHECK (maxPeak <= 0.501f);
}

TEST_CASE ("Mr Translate forgets an old safety reason when it is closed", "[dsp][translate]")
{
    ms::dsp::TranslateMonitor monitor;
    monitor.prepare (48000.0, 128);
    monitor.notifySafetyDisengage (ms::dsp::TranslateSafetyReason::recording);
    REQUIRE (monitor.telemetry().safetyReason == ms::dsp::TranslateSafetyReason::recording);
    monitor.disengage();
    CHECK (monitor.telemetry().safetyReason == ms::dsp::TranslateSafetyReason::none);
}
