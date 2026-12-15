#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/VocalRider.h>

#include <atomic>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;
using namespace ms::dsp::vocalRider;

namespace
{
    [[nodiscard]] float dbToLin (float db) { return std::pow (10.0f, db * 0.05f); }

    [[nodiscard]] float rmsDb (const std::vector<float>& buf, int start, int end)
    {
        double sum = 0.0;
        const int n = std::max (1, end - start);
        for (int i = start; i < end; ++i)
            sum += static_cast<double> (buf[static_cast<size_t> (i)]) * buf[static_cast<size_t> (i)];
        const double rms = std::sqrt (sum / n);
        return rms > 1.0e-6 ? static_cast<float> (20.0 * std::log10 (rms)) : -120.0f;
    }

    // Generates a realistic voiced vocal-like harmonic tone (fundamental + 2nd/3rd harmonics) at target RMS dBFS.
    void addVoicedSpan (std::vector<float>& buf, double sr, double startSec, double endSec, float rmsDbfs, double f0 = 260.0)
    {
        const int i0 = std::max (0, static_cast<int> (std::lround (startSec * sr)));
        const int i1 = std::min (static_cast<int> (buf.size()), static_cast<int> (std::lround (endSec * sr)));
        const float targetRms = dbToLin (rmsDbfs);
        // Raw waveform: sin + 0.45*sin(2f) + 0.2*sin(3f) has RMS = sqrt((1 + 0.2025 + 0.04)/2) = 0.7882
        const float scale = targetRms / 0.7882f;
        const int fade = static_cast<int> (std::lround (0.015 * sr));
        for (int i = i0; i < i1; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            float env = 1.0f;
            if (i - i0 < fade) env = static_cast<float> (i - i0) / static_cast<float> (std::max (1, fade));
            if (i1 - i < fade) env = std::min (env, static_cast<float> (i1 - i) / static_cast<float> (std::max (1, fade)));
            const float s = static_cast<float> (std::sin (2.0 * std::numbers::pi * f0 * t)
                                                + 0.45 * std::sin (2.0 * std::numbers::pi * 2.0 * f0 * t)
                                                + 0.20 * std::sin (2.0 * std::numbers::pi * 3.0 * f0 * t));
            buf[static_cast<size_t> (i)] += env * scale * s;
        }
    }

    // Generates a deterministic high-frequency unvoiced breath-like inhale (filtered pseudo-noise > 3 kHz).
    void addBreathSpan (std::vector<float>& buf, double sr, double startSec, double endSec, float rmsDbfs)
    {
        const int i0 = std::max (0, static_cast<int> (std::lround (startSec * sr)));
        const int i1 = std::min (static_cast<int> (buf.size()), static_cast<int> (std::lround (endSec * sr)));
        const float scale = dbToLin (rmsDbfs) * 2.2f;
        std::uint32_t rng = 0x13579bdfu;
        float prev = 0.0f;
        for (int i = i0; i < i1; ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const float white = (static_cast<float> ((rng >> 8) & 0xffffffu) / 8388608.0f) - 1.0f;
            const float hf = white - 0.92f * prev; // steep HF emphasis
            prev = white;
            buf[static_cast<size_t> (i)] += scale * hf;
        }
    }
}

TEST_CASE ("F01 Vocal Rider: defaults, sidechain registration, presets, and bit-transparent Written Curve unity", "[dsp][vocalRider]")
{
    REQUIRE (effectTypeFromString ("mrVocalRider") == EffectType::mrVocalRider);
    REQUIRE (std::string (toString (EffectType::mrVocalRider)) == "mrVocalRider");
    REQUIRE (std::string (displayName (EffectType::mrVocalRider)) == "Mr Vocal Rider");
    REQUIRE (supportsSidechain (EffectType::mrVocalRider));

    const auto& sp = specs();
    REQUIRE (sp.size() == 9);
    REQUIRE (sp[maxUpIndex].defaultValue == Approx (3.0f));
    REQUIRE (sp[maxDownIndex].defaultValue == Approx (3.0f));
    REQUIRE (sp[breathProtectIndex].defaultValue == Approx (1.0f));
    REQUIRE (builtInPresets (EffectType::mrVocalRider).size() == 6);

    auto fx = create();
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == 0);
    fx->prepare (48000.0, 256);

    // Default Written Curve mode at 0.0 dB rideGain must be bit-transparent unity
    std::vector<float> l (512), r (512);
    for (int i = 0; i < 512; ++i)
    {
        l[static_cast<size_t> (i)] = 0.25f * std::sin (0.05f * static_cast<float> (i));
        r[static_cast<size_t> (i)] = 0.20f * std::cos (0.07f * static_cast<float> (i));
    }
    const auto origL = l, origR = r;
    fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
    for (int i = 0; i < 512; ++i)
    {
        REQUIRE (l[static_cast<size_t> (i)] == origL[static_cast<size_t> (i)]);
        REQUIRE (r[static_cast<size_t> (i)] == origR[static_cast<size_t> (i)]);
    }
}

TEST_CASE ("F01 Vocal Rider offline: quiet verse to loud chorus, solo voice, no backing bus, silent reference, gap hold, breath guard", "[dsp][vocalRider]")
{
    constexpr double sr = 48000.0;
    constexpr int total = static_cast<int> (sr * 5.0);

    // Quiet verse (-24 dBFS, 0.3..1.6 s) -> Silent gap (1.6..2.4 s) -> Breath (2.4..2.65 s, -28 dBFS HF) -> Loud chorus (-12 dBFS, 2.7..4.5 s)
    std::vector<float> vocal (static_cast<size_t> (total), 0.0f);
    addVoicedSpan (vocal, sr, 0.30, 1.60, -24.0f, 240.0);
    addBreathSpan (vocal, sr, 2.40, 2.65, -28.0f);
    addVoicedSpan (vocal, sr, 2.70, 4.50, -12.0f, 340.0);

    Settings s;
    s.targetDb = 0.0f;
    s.maxUpDb = 3.0f;
    s.maxDownDb = 3.0f;
    s.sensitivity = 0.85f;
    s.smoothingMs = 120.0f;
    s.breathProtect = true;
    s.edgeFadeMs = 60.0f;

    // 1. Solo voice (no backing bus)
    const auto soloRes = analyzeOffline (vocal.data(), vocal.data(), total, nullptr, nullptr, 0, sr, s);
    REQUIRE (soloRes.valid);
    REQUIRE_FALSE (soloRes.cancelled);
    REQUIRE_FALSE (soloRes.hasActiveBacking);
    REQUIRE (soloRes.phrases.size() >= 2);
    REQUIRE (soloRes.maxUpAppliedDb <= s.maxUpDb + 1.0e-3f);
    REQUIRE (soloRes.maxDownAppliedDb <= s.maxDownDb + 1.0e-3f);
    REQUIRE (soloRes.gapMaxUpwardDb <= 0.05f); // Gap gets no upward ride!
    REQUIRE (soloRes.voicedSpreadAfterDb < soloRes.voicedSpreadBeforeDb - 2.0f);

    const auto soloCurve = buildCurve (soloRes);
    REQUIRE (soloCurve.size() >= 4);
    // Selection edges start and end cleanly at 0.0 dB
    REQUIRE (soloCurve.front().gainDb == Approx (0.0f).margin (0.01f));
    REQUIRE (soloCurve.back().gainDb == Approx (0.0f).margin (0.01f));

    // Check quiet verse lifted up, loud chorus trimmed down, silent gap <= 0 dB, breath not lifted
    const float verseGain = evaluateCurveDb (soloCurve, 0.95);
    const float gapGain   = evaluateCurveDb (soloCurve, 2.00);
    const float breathGain = evaluateCurveDb (soloCurve, 2.52);
    const float chorusGain = evaluateCurveDb (soloCurve, 3.60);
    REQUIRE (verseGain > 1.5f);
    REQUIRE (verseGain <= 3.01f);
    REQUIRE (chorusGain < -1.5f);
    REQUIRE (chorusGain >= -3.01f);
    REQUIRE (gapGain <= 0.05f);
    REQUIRE (breathGain <= 0.1f);

    // 2. Silent reference buffer behaves identically to no backing bus (never blows up or slams down)
    std::vector<float> silentMusic (static_cast<size_t> (total), 0.0f);
    const auto silentRes = analyzeOffline (vocal.data(), vocal.data(), total,
                                           silentMusic.data(), silentMusic.data(), total, sr, s);
    REQUIRE (silentRes.valid);
    REQUIRE_FALSE (silentRes.hasActiveBacking);
    REQUIRE (silentRes.maxUpAppliedDb == Approx (soloRes.maxUpAppliedDb).margin (0.05f));
    REQUIRE (silentRes.maxDownAppliedDb == Approx (soloRes.maxDownAppliedDb).margin (0.05f));

    // 3. Voice plus music: backing rises from -20 dBFS (verse) to -14 dBFS (chorus); vocal is -24 dBFS (verse) and -12 dBFS (chorus)
    std::vector<float> music (static_cast<size_t> (total), 0.0f);
    addVoicedSpan (music, sr, 0.00, 2.40, -20.0f, 130.0);
    addVoicedSpan (music, sr, 2.40, 5.00, -14.0f, 130.0);

    const auto musicRes = analyzeOffline (vocal.data(), vocal.data(), total,
                                          music.data(), music.data(), total, sr, s);
    REQUIRE (musicRes.valid);
    REQUIRE (musicRes.hasActiveBacking);
    REQUIRE (musicRes.maxUpAppliedDb <= 3.01f);
    REQUIRE (musicRes.maxDownAppliedDb <= 3.01f);
    REQUIRE (musicRes.gapMaxUpwardDb <= 0.05f);
    // Relative voice-to-music spread shrinks substantially on voiced sections
    REQUIRE (musicRes.voicedSpreadAfterDb < musicRes.voicedSpreadBeforeDb - 2.0f);

    // 4. Per-phrase acceptance: skip Phrase 1, accept Phrase 2 only -> Phrase 1 stays at 0.0 dB
    std::vector<bool> acceptMask (musicRes.phrases.size(), false);
    acceptMask.back() = true;
    const auto partialCurve = buildCurve (musicRes, &acceptMask);
    REQUIRE (std::abs (evaluateCurveDb (partialCurve, 0.95)) < 0.05f);
    REQUIRE (evaluateCurveDb (partialCurve, 3.60) < -0.5f);

    // 5. Render preview matches expected dB change on voiced sections
    std::vector<float> outL (static_cast<size_t> (total)), outR (static_cast<size_t> (total));
    renderPreview (vocal.data(), vocal.data(), outL.data(), outR.data(), total, sr, 0.0, soloCurve);
    const float verseBefore = rmsDb (vocal, static_cast<int> (0.6 * sr), static_cast<int> (1.3 * sr));
    const float verseAfter  = rmsDb (outL,  static_cast<int> (0.6 * sr), static_cast<int> (1.3 * sr));
    REQUIRE ((verseAfter - verseBefore) == Approx (verseGain).margin (0.25f));
}

TEST_CASE ("F01 Vocal Rider: cooperative cancellation, sample-rate matrix (44.1/48/96 kHz), real-time mode & NaN safety", "[dsp][vocalRider]")
{
    // Cancellation check
    std::vector<float> v (48000, 0.1f);
    std::atomic<bool> cancel { true };
    const auto cancelled = analyzeOffline (v.data(), nullptr, static_cast<int> (v.size()), nullptr, nullptr, 0, 48000.0, {}, &cancel);
    REQUIRE (cancelled.cancelled);
    REQUIRE_FALSE (cancelled.valid);

    // Real-time riding across 44.1, 48, and 96 kHz with sidechain, gap hold, bounds, and NaN resilience
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = create();
        fx->prepare (sr, 512);
        fx->setParam (modeIndex, 1.0f);      // Real-Time Ride
        fx->setParam (targetIndex, 0.0f);
        fx->setParam (maxUpIndex, 3.0f);
        fx->setParam (maxDownIndex, 3.0f);
        fx->setParam (sensitivityIndex, 80.0f);
        fx->setParam (smoothingIndex, 80.0f);
        fx->setParam (breathProtectIndex, 1.0f);

        const int total = static_cast<int> (sr * 1.5);
        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);
        std::vector<float> sc (static_cast<size_t> (total), 0.0f);
        addVoicedSpan (l, sr, 0.05, 0.55, -24.0f, 260.0); // quiet -> boost up to +3 dB
        // 0.55..0.95 silent gap -> hold, no upward lift
        addVoicedSpan (l, sr, 0.95, 1.45, -10.0f, 310.0); // loud -> trim down to -3 dB
        r = l;
        addVoicedSpan (sc, sr, 0.0, 1.5, -18.0f, 120.0);  // steady -18 dBFS backing bus

        // Inject NaN/Inf in middle to verify finite output safety
        l[100] = std::numeric_limits<float>::quiet_NaN();
        sc[100] = std::numeric_limits<float>::infinity();

        float maxSeenUp = -99.0f, minSeenDown = 99.0f;
        float gapGainAtMid = 0.0f;
        for (int pos = 0; pos < total; pos += 256)
        {
            const int n = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, n, sc.data() + pos, sc.data() + pos, 120.0);
            const auto tel = readTelemetry (*fx);
            maxSeenUp = std::max (maxSeenUp, tel.appliedGainDb);
            minSeenDown = std::min (minSeenDown, tel.appliedGainDb);
            const double tSec = static_cast<double> (pos) / sr;
            if (std::abs (tSec - 0.85) < 0.02)
                gapGainAtMid = tel.appliedGainDb;
        }

        for (int i = 0; i < total; ++i)
        {
            REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
            REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
        }
        REQUIRE (maxSeenUp > 1.0f);
        REQUIRE (maxSeenUp <= 3.05f);
        REQUIRE (minSeenDown < -1.0f);
        REQUIRE (minSeenDown >= -3.05f);
        REQUIRE (gapGainAtMid <= 0.25f); // Settled down cleanly in gap (no upward lift)
    }
}
