#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/MouthRepair.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace ms::dsp::mouthRepair;

namespace
{
    constexpr double kPi    = 3.14159265358979323846;
    constexpr double kTwoPi = 6.28318530717958647692;

    float maxAbsInWindow (const std::vector<float>& x, int a, int b)
    {
        a = std::clamp (a, 0, static_cast<int> (x.size()));
        b = std::clamp (b, a, static_cast<int> (x.size()));
        float pk = 0.0f;
        for (int i = a; i < b; ++i)
            pk = std::max (pk, std::abs (x[static_cast<size_t> (i)]));
        return pk;
    }

    float rmsInWindow (const std::vector<float>& x, int a, int b)
    {
        a = std::clamp (a, 0, static_cast<int> (x.size()));
        b = std::clamp (b, a, static_cast<int> (x.size()));
        if (b <= a) return 0.0f;
        double sum = 0.0;
        for (int i = a; i < b; ++i)
            sum += static_cast<double> (x[static_cast<size_t> (i)]) * static_cast<double> (x[static_cast<size_t> (i)]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (b - a)));
    }
}

TEST_CASE ("F05 Mouth Repair - detects clicks and P/B plosives separately, zero FP on T/breaths/pick/clean", "[f05][mouth][dsp]")
{
    constexpr double sr = 48000.0;
    const int n = static_cast<int> (sr * 4.5);
    std::vector<float> buf (static_cast<size_t> (n), 0.0f);

    std::uint32_t rng = 0xF0512345u;
    auto nextNoise = [&rng]() -> float
    {
        rng = rng * 1664525u + 1013904223u;
        return (static_cast<float> ((rng >> 8) & 0xFFFFu) / 32768.0f) - 1.0f;
    };

    // 1. Clean vocal vowel baseline: 0.15..1.40 s (should NEVER trigger FP)
    for (int i = static_cast<int> (0.15 * sr); i < static_cast<int> (1.40 * sr); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        buf[static_cast<size_t> (i)] += static_cast<float> (0.14 * std::sin (kTwoPi * 230.0 * t)
                                                          + 0.07 * std::sin (kTwoPi * 460.0 * t));
    }

    // 2. Inserted Mouth Click #1 at 0.45 s (1.6 ms HF spike)
    const int click1Start = static_cast<int> (0.450 * sr);
    const int click1Len   = static_cast<int> (0.0016 * sr);
    for (int i = 0; i < click1Len; ++i)
    {
        const double u = static_cast<double> (i) / static_cast<double> (click1Len);
        const double t = static_cast<double> (i) / sr;
        buf[static_cast<size_t> (click1Start + i)] += static_cast<float> (0.52 * std::sin (kPi * u) * std::sin (kTwoPi * 4400.0 * t));
    }

    // 3. Inserted 'P' Plosive wind burst at 0.90..0.965 s (62 Hz sub-bass puff)
    const int plo1Start = static_cast<int> (0.900 * sr);
    const int plo1Len   = static_cast<int> (0.065 * sr);
    for (int i = 0; i < plo1Len; ++i)
    {
        const double u = static_cast<double> (i) / static_cast<double> (plo1Len);
        const double t = static_cast<double> (i) / sr;
        buf[static_cast<size_t> (plo1Start + i)] += static_cast<float> (0.48 * std::sin (kPi * u) * std::sin (kTwoPi * 62.0 * t));
    }

    // 4. Negative Control A: 'T' consonant burst at 1.65..1.685 s (35 ms HF fricative, NOT a click or plosive)
    {
        const int s0 = static_cast<int> (1.650 * sr);
        const int len = static_cast<int> (0.035 * sr);
        float prev = 0.0f;
        for (int i = 0; i < len; ++i)
        {
            const double u = static_cast<double> (i) / static_cast<double> (len);
            const float wn = nextNoise();
            const float hp = wn - 0.85f * prev;
            prev = wn;
            buf[static_cast<size_t> (s0 + i)] += static_cast<float> (0.18 * std::sin (kPi * u) * hp);
        }
    }

    // 5. Negative Control B: Breath at 2.00..2.22 s (220 ms broadband airy inhale, NOT a click or plosive)
    {
        const int s0 = static_cast<int> (2.000 * sr);
        const int len = static_cast<int> (0.220 * sr);
        float prev = 0.0f;
        for (int i = 0; i < len; ++i)
        {
            const double u = static_cast<double> (i) / static_cast<double> (len);
            const float wn = nextNoise();
            const float hp = wn - 0.70f * prev;
            prev = wn;
            buf[static_cast<size_t> (s0 + i)] += static_cast<float> (0.08 * std::sin (kPi * u) * hp);
        }
    }

    // 6. Negative Control C: Guitar pick attack at 2.55 s (2 ms transient immediately followed by loud sustained chord)
    {
        const int s0 = static_cast<int> (2.550 * sr);
        const int noteLen = static_cast<int> (0.45 * sr);
        for (int i = 0; i < noteLen; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float pick = (i < static_cast<int> (0.002 * sr))
                                   ? static_cast<float> (0.35 * std::sin (kTwoPi * 3600.0 * t))
                                   : 0.0f;
            const double bodyEnv = std::exp (-t * 2.5);
            const float body = static_cast<float> (bodyEnv * (0.26 * std::sin (kTwoPi * 220.0 * t)
                                                            + 0.18 * std::sin (kTwoPi * 330.0 * t)
                                                            + 0.14 * std::sin (kTwoPi * 440.0 * t)
                                                            + 0.08 * std::sin (kTwoPi * 660.0 * t)));
            buf[static_cast<size_t> (s0 + i)] += pick + body;
        }
    }

    // 7. Inserted Mouth Click #2 at 3.35 s (1.4 ms isolated click in quiet pause)
    const int click2Start = static_cast<int> (3.350 * sr);
    const int click2Len   = static_cast<int> (0.0014 * sr);
    for (int i = 0; i < click2Len; ++i)
    {
        const double u = static_cast<double> (i) / static_cast<double> (click2Len);
        const double t = static_cast<double> (i) / sr;
        buf[static_cast<size_t> (click2Start + i)] += static_cast<float> (0.46 * std::sin (kPi * u) * std::sin (kTwoPi * 3900.0 * t));
    }

    // 8. Inserted 'B' Plosive wind burst at 3.80..3.87 s (70 Hz sub-bass puff)
    const int plo2Start = static_cast<int> (3.800 * sr);
    const int plo2Len   = static_cast<int> (0.070 * sr);
    for (int i = 0; i < plo2Len; ++i)
    {
        const double u = static_cast<double> (i) / static_cast<double> (plo2Len);
        const double t = static_cast<double> (i) / sr;
        buf[static_cast<size_t> (plo2Start + i)] += static_cast<float> (0.44 * std::sin (kPi * u) * std::sin (kTwoPi * 70.0 * t));
    }

    const auto detected = detect ({ buf.data() }, n, sr);

    // Record exact True Positives, False Positives, and False Negatives
    bool foundClick1 = false, foundClick2 = false;
    bool foundPlo1 = false, foundPlo2 = false;
    int falsePositives = 0;

    for (const auto& ev : detected)
    {
        const double centerSec = 0.5 * static_cast<double> (ev.startSample + ev.endSample) / sr;
        if (ev.kind == EventKind::mouthClick && std::abs (centerSec - 0.451) < 0.020)
            foundClick1 = true;
        else if (ev.kind == EventKind::mouthClick && std::abs (centerSec - 3.351) < 0.020)
            foundClick2 = true;
        else if (ev.kind == EventKind::plosive && std::abs (centerSec - 0.932) < 0.045)
            foundPlo1 = true;
        else if (ev.kind == EventKind::plosive && std::abs (centerSec - 3.835) < 0.045)
            foundPlo2 = true;
        else
            ++falsePositives;
    }

    const int missedEvents = (! foundClick1 ? 1 : 0) + (! foundClick2 ? 1 : 0)
                           + (! foundPlo1 ? 1 : 0) + (! foundPlo2 ? 1 : 0);

    INFO ("F05 Detection Metrics: total=" << detected.size() << " missed(FN)=" << missedEvents << " FP=" << falsePositives);
    CHECK (missedEvents == 0);
    CHECK (falsePositives == 0);
}

TEST_CASE ("F05 Mouth Repair - click interpolation, localized plosive cut, rejected events untouched, exact removed delta", "[f05][mouth][dsp]")
{
    constexpr double sr = 48000.0;
    const int n = static_cast<int> (sr * 2.2);
    std::vector<float> buf (static_cast<size_t> (n), 0.0f);

    // Two clicks (0.40s accepted, 0.80s REJECTED) + two plosives (1.20s accepted, 1.70s REJECTED)
    const int c1 = static_cast<int> (0.400 * sr);
    const int c2 = static_cast<int> (0.800 * sr);
    const int cLen = static_cast<int> (0.0016 * sr);
    for (int i = 0; i < cLen; ++i)
    {
        const double u = static_cast<double> (i) / static_cast<double> (cLen);
        const double t = static_cast<double> (i) / sr;
        const float spk = static_cast<float> (0.55 * std::sin (kPi * u) * std::sin (kTwoPi * 4200.0 * t));
        buf[static_cast<size_t> (c1 + i)] += spk;
        buf[static_cast<size_t> (c2 + i)] += spk;
    }

    const int p1 = static_cast<int> (1.200 * sr);
    const int p2 = static_cast<int> (1.700 * sr);
    const int pLen = static_cast<int> (0.065 * sr);
    for (int i = 0; i < pLen; ++i)
    {
        const double u = static_cast<double> (i) / static_cast<double> (pLen);
        const double t = static_cast<double> (i) / sr;
        const float puff = static_cast<float> (0.46 * std::sin (kPi * u) * std::sin (kTwoPi * 62.0 * t));
        buf[static_cast<size_t> (p1 + i)] += puff;
        buf[static_cast<size_t> (p2 + i)] += puff;
    }

    auto events = detect ({ buf.data() }, n, sr);
    REQUIRE (events.size() == 4);

    // Reject click #2 (near 0.80s) and plosive #2 (near 1.70s)
    for (auto& ev : events)
    {
        const double centerSec = 0.5 * static_cast<double> (ev.startSample + ev.endSample) / sr;
        if (std::abs (centerSec - 0.801) < 0.03 || std::abs (centerSec - 1.732) < 0.05)
            ev.accepted = false;
    }

    std::vector<float> out (static_cast<size_t> (n), 0.0f);
    std::vector<float> rem (static_cast<size_t> (n), 0.0f);

    ApplyRequest req;
    req.events = events;
    req.plosiveReduction = 0.90f;
    req.removedOnly = false;
    const auto rep = apply ({ buf.data() }, { out.data() }, n, sr, req);
    REQUIRE (rep.ok);
    CHECK (rep.clicksRepaired == 1);
    CHECK (rep.plosivesRepaired == 1);
    CHECK (rep.eventsSkipped == 2);

    // Accepted click #1 must be strongly suppressed (> 16 dB peak drop)
    const float c1Before = maxAbsInWindow (buf, c1, c1 + cLen);
    const float c1After  = maxAbsInWindow (out, c1, c1 + cLen);
    CHECK (20.0f * std::log10 ((c1Before + 1.0e-7f) / (c1After + 1.0e-7f)) > 16.0f);

    // Accepted plosive #1 must be strongly attenuated (> 10 dB RMS drop)
    const float p1Before = rmsInWindow (buf, p1, p1 + pLen);
    const float p1After  = rmsInWindow (out, p1, p1 + pLen);
    CHECK (20.0f * std::log10 ((p1Before + 1.0e-7f) / (p1After + 1.0e-7f)) > 10.0f);

    // REJECTED click #2 and plosive #2 MUST be 100% bit-for-bit untouched!
    for (int i = c2 - 100; i < c2 + cLen + 100; ++i)
        REQUIRE (out[static_cast<size_t> (i)] == buf[static_cast<size_t> (i)]);
    for (int i = p2 - 100; i < p2 + pLen + 100; ++i)
        REQUIRE (out[static_cast<size_t> (i)] == buf[static_cast<size_t> (i)]);

    // Exact removed-sound complement: out + rem == buf (< 1e-6)
    ApplyRequest remReq = req;
    remReq.removedOnly = true;
    const auto remRep = apply ({ buf.data() }, { rem.data() }, n, sr, remReq);
    REQUIRE (remRep.ok);
    float maxErr = 0.0f;
    for (int i = 0; i < n; ++i)
        maxErr = std::max (maxErr, std::abs ((out[static_cast<size_t> (i)] + rem[static_cast<size_t> (i)]) - buf[static_cast<size_t> (i)]));
    CHECK (maxErr < 1.0e-6f);

    // Cooperative cancellation
    std::atomic<bool> cancel { true };
    const auto cancelRep = apply ({ buf.data() }, { out.data() }, n, sr, req, &cancel);
    CHECK_FALSE (cancelRep.ok);
    CHECK (cancelRep.cancelled);
}
