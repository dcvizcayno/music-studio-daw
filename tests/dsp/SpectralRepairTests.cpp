#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/SpectralRepair.h>

#include <atomic>
#include <cmath>
#include <numbers>
#include <vector>

using Catch::Approx;
using namespace ms::dsp::spectralRepair;

namespace
{
    // Goertzel DFT bin magnitude (linear) for a known frequency over [s0, s1)
    [[nodiscard]] float toneMagnitudeDb (const std::vector<float>& x, int s0, int s1, double sr, double targetHz)
    {
        const int n = std::max (1, s1 - s0);
        const double w = 2.0 * std::numbers::pi * targetHz / sr;
        double re = 0.0, im = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double sample = x[static_cast<size_t> (s0 + i)];
            re += sample * std::cos (w * i);
            im -= sample * std::sin (w * i);
        }
        const double mag = 2.0 * std::hypot (re, im) / static_cast<double> (n);
        return mag > 1.0e-7 ? static_cast<float> (20.0 * std::log10 (mag)) : -140.0f;
    }
}

TEST_CASE ("F02 Spectral Repair: injected whistle attenuate, isolate, removed-sound complement, repair interpolate & freehand", "[dsp][spectralRepair]")
{
    constexpr double sr = 48000.0;
    constexpr int total = static_cast<int> (sr * 2.0);

    // Stereo signal: continuous 220 Hz vocal-like fundamental + short 3500 Hz whistle at 0.80..1.20 s
    std::vector<float> inL (static_cast<size_t> (total)), inR (static_cast<size_t> (total));
    for (int i = 0; i < total; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const float baseL = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t));
        const float baseR = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t + 0.3));
        float whistle = 0.0f;
        if (t >= 0.80 && t <= 1.20)
        {
            float env = 1.0f;
            if (t - 0.80 < 0.01) env = static_cast<float> ((t - 0.80) / 0.01);
            if (1.20 - t < 0.01) env = std::min (env, static_cast<float> ((1.20 - t) / 0.01));
            whistle = 0.35f * env * static_cast<float> (std::sin (2.0 * std::numbers::pi * 3500.0 * t));
        }
        inL[static_cast<size_t> (i)] = baseL + whistle;
        inR[static_cast<size_t> (i)] = baseR + whistle;
    }

    const int w0 = static_cast<int> (0.85 * sr);
    const int w1 = static_cast<int> (1.15 * sr);
    const float whistleBeforeDb = toneMagnitudeDb (inL, w0, w1, sr, 3500.0);
    const float baseBeforeDb    = toneMagnitudeDb (inL, w0, w1, sr, 220.0);

    const float* inPtrs[2] { inL.data(), inR.data() };
    std::vector<float> outL (static_cast<size_t> (total)), outR (static_cast<size_t> (total));
    float* outPtrs[2] { outL.data(), outR.data() };

    Request req;
    req.operation = Operation::attenuate;
    req.attenuationDb = 30.0f;
    req.selection.shape = SelectionShape::rectangle;
    req.selection.startSec = 0.78;
    req.selection.endSec = 1.22;
    req.selection.lowHz = 3100.0f;
    req.selection.highHz = 3900.0f;
    req.selection.featherTimeMs = 12.0f;
    req.selection.featherOctaves = 0.12f;

    // 1. Attenuate: strong reduction on 3500 Hz whistle, 220 Hz preserved, outside bit-identical
    const auto attenRep = process (inPtrs, outPtrs, 2, total, sr, req);
    REQUIRE (attenRep.ok);
    REQUIRE (attenRep.channelsProcessed == 2);
    REQUIRE (attenRep.samplesProcessed == total);

    const float whistleAfterDb = toneMagnitudeDb (outL, w0, w1, sr, 3500.0);
    const float baseAfterDb    = toneMagnitudeDb (outL, w0, w1, sr, 220.0);
    const float whistleAfterR  = toneMagnitudeDb (outR, w0, w1, sr, 3500.0);
    REQUIRE ((whistleBeforeDb - whistleAfterDb) > 24.0f);
    REQUIRE ((whistleBeforeDb - whistleAfterR)  > 24.0f); // Both stereo channels aligned & attenuated equally
    REQUIRE (std::abs (baseAfterDb - baseBeforeDb) < 0.25f);
    REQUIRE (attenRep.outsideMaxDeltaDb <= -95.0f);       // Outside region untouched!

    // 2. Removed-Sound Monitoring: exact complement processed + removed == dry
    std::vector<float> remL (static_cast<size_t> (total)), remR (static_cast<size_t> (total));
    float* remPtrs[2] { remL.data(), remR.data() };
    Request remReq = req;
    remReq.operation = Operation::removedSound;
    remReq.monitorTarget = Operation::attenuate;
    const auto remRep = process (inPtrs, remPtrs, 2, total, sr, remReq);
    REQUIRE (remRep.ok);
    float maxCompErr = 0.0f;
    for (int i = 0; i < total; ++i)
    {
        maxCompErr = std::max (maxCompErr, std::abs ((outL[static_cast<size_t> (i)] + remL[static_cast<size_t> (i)]) - inL[static_cast<size_t> (i)]));
        maxCompErr = std::max (maxCompErr, std::abs ((outR[static_cast<size_t> (i)] + remR[static_cast<size_t> (i)]) - inR[static_cast<size_t> (i)]));
    }
    REQUIRE (maxCompErr < 1.0e-5f);
    // Removed sound contains the 3500 Hz whistle and NOT the 220 Hz base
    REQUIRE (toneMagnitudeDb (remL, w0, w1, sr, 3500.0) > whistleBeforeDb - 1.5f);
    REQUIRE (toneMagnitudeDb (remL, w0, w1, sr, 220.0) < baseBeforeDb - 30.0f);

    // 3. Isolate: keeps 3500 Hz whistle, suppresses 220 Hz base
    Request isoReq = req;
    isoReq.operation = Operation::isolate;
    isoReq.attenuationDb = 36.0f;
    const auto isoRep = process (inPtrs, outPtrs, 2, total, sr, isoReq);
    REQUIRE (isoRep.ok);
    REQUIRE (toneMagnitudeDb (outL, w0, w1, sr, 3500.0) > whistleBeforeDb - 1.5f);
    REQUIRE (toneMagnitudeDb (outL, w0, w1, sr, 220.0) < baseBeforeDb - 28.0f);

    // 4. Repair by Interpolation (distinct operation): replaces whistle from clean neighbor frames/bins
    Request repReq = req;
    repReq.operation = Operation::repairInterpolate;
    const auto interpRep = process (inPtrs, outPtrs, 2, total, sr, repReq);
    REQUIRE (interpRep.ok);
    const float whistleRepairedDb = toneMagnitudeDb (outL, w0, w1, sr, 3500.0);
    const float baseRepairedDb    = toneMagnitudeDb (outL, w0, w1, sr, 220.0);
    REQUIRE ((whistleBeforeDb - whistleRepairedDb) > 18.0f);
    REQUIRE (std::abs (baseRepairedDb - baseBeforeDb) < 0.25f);
    REQUIRE (interpRep.outsideMaxDeltaDb <= -95.0f);

    // 5. Freehand polygon selection covering the whistle
    Request polyReq = req;
    polyReq.selection.shape = SelectionShape::freehand;
    polyReq.selection.polygon = {
        { 0.78, 3150.0f }, { 1.22, 3150.0f }, { 1.22, 3850.0f }, { 0.78, 3850.0f }
    };
    const auto polyRep = process (inPtrs, outPtrs, 2, total, sr, polyReq);
    REQUIRE (polyRep.ok);
    REQUIRE ((whistleBeforeDb - toneMagnitudeDb (outL, w0, w1, sr, 3500.0)) > 24.0f);

    // 6. Spectrogram grid peaks at the whistle's time & frequency row
    const auto grid = computeSpectrogram (inL.data(), inR.data(), total, sr, 0.0, 2.0, 40.0f, 20000.0f, 128, 96);
    REQUIRE (grid.db.size() == 128u * 96u);
    const int whistleCol = 64; // t = 1.0 s (center of 0..2 s)
    const int whistleRow = static_cast<int> (std::lround (hzToNormY (3500.0f, 40.0f, 20000.0f) * 95.0f));
    const int quietCol   = 16; // t = 0.25 s (no whistle)
    const float peakAtWhistle = grid.db[static_cast<size_t> (whistleRow) * 128u + static_cast<size_t> (whistleCol)];
    const float levelOutside  = grid.db[static_cast<size_t> (whistleRow) * 128u + static_cast<size_t> (quietCol)];
    REQUIRE (peakAtWhistle > levelOutside + 35.0f);
}

TEST_CASE ("F02 Spectral Repair: boundary selections touching first & last sample, stale/empty rejection, cancellation & rates", "[dsp][spectralRepair]")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const int total = static_cast<int> (sr * 0.6);
        std::vector<float> in (static_cast<size_t> (total)), out (static_cast<size_t> (total));
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            in[static_cast<size_t> (i)] = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 300.0 * t))
                                        + 0.30f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 4000.0 * t));
        }
        const float* inPtr[1] { in.data() };
        float* outPtr[1] { out.data() };

        // Selection touching sample 0 (0.00..0.15 s)
        Request firstReq;
        firstReq.operation = Operation::attenuate;
        firstReq.attenuationDb = 24.0f;
        firstReq.selection.startSec = 0.0;
        firstReq.selection.endSec = 0.15;
        firstReq.selection.lowHz = 3500.0f;
        firstReq.selection.highHz = 4500.0f;
        const auto rFirst = process (inPtr, outPtr, 1, total, sr, firstReq);
        REQUIRE (rFirst.ok);
        for (float v : out) REQUIRE (std::isfinite (v));
        REQUIRE (toneMagnitudeDb (out, 0, static_cast<int> (0.12 * sr), sr, 4000.0)
                 < toneMagnitudeDb (in, 0, static_cast<int> (0.12 * sr), sr, 4000.0) - 18.0f);
        // Sample near end stays untouched
        REQUIRE (std::abs (out.back() - in.back()) < 1.0e-5f);

        // Selection touching last sample N-1 (0.45..0.60 s)
        Request lastReq = firstReq;
        lastReq.selection.startSec = 0.45;
        lastReq.selection.endSec = 0.60;
        const auto rLast = process (inPtr, outPtr, 1, total, sr, lastReq);
        REQUIRE (rLast.ok);
        for (float v : out) REQUIRE (std::isfinite (v));
        REQUIRE (toneMagnitudeDb (out, static_cast<int> (0.48 * sr), total, sr, 4000.0)
                 < toneMagnitudeDb (in, static_cast<int> (0.48 * sr), total, sr, 4000.0) - 18.0f);
        REQUIRE (std::abs (out.front() - in.front()) < 1.0e-5f);
    }

    // Empty, stale file, stale revision, and cancelled rejections
    std::vector<float> buf (4096, 0.1f), out (4096, 0.0f);
    const float* ip[1] { buf.data() };
    float* op[1] { out.data() };

    Request emptyReq;
    emptyReq.selection.startSec = 0.02;
    emptyReq.selection.endSec = 0.02; // empty time span
    REQUIRE_FALSE (process (ip, op, 1, 4096, 48000.0, emptyReq).ok);

    Request staleFileReq;
    staleFileReq.selection.startSec = 0.01;
    staleFileReq.selection.endSec = 0.05;
    staleFileReq.selection.lowHz = 500.0f;
    staleFileReq.selection.highHz = 2000.0f;
    staleFileReq.selection.sourceFile = "take_v1.wav";
    staleFileReq.expectedSourceFile = "take_v2.wav";
    REQUIRE_FALSE (process (ip, op, 1, 4096, 48000.0, staleFileReq).ok);

    Request staleRevReq = staleFileReq;
    staleRevReq.expectedSourceFile = "take_v1.wav";
    staleRevReq.selection.sourceRevision = 10;
    staleRevReq.expectedRevision = 11;
    REQUIRE_FALSE (process (ip, op, 1, 4096, 48000.0, staleRevReq).ok);

    std::atomic<bool> cancel { true };
    Request validReq = staleFileReq;
    validReq.expectedSourceFile = "take_v1.wav";
    const auto cRep = process (ip, op, 1, 4096, 48000.0, validReq, &cancel);
    REQUIRE (cRep.cancelled);
    REQUIRE_FALSE (cRep.ok);
}
