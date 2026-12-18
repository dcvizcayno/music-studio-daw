#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/PitchDetector.h>
#include <ms/dsp/VocalPitchEditor.h>

#include <atomic>
#include <cmath>
#include <numbers>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    // Synthesizes a 3-note monophonic vocal phrase with a sibilant consonant between notes 1 and 2:
    //   0.05..0.65 s: Note 1 = E4 -30 ct with 5.5 Hz +/-24 ct vibrato and -20 ct slow downward drift
    //   0.70..0.84 s: Unvoiced high-frequency sibilant "s" burst
    //   0.90..1.50 s: Note 2 = G4 (untouched reference)
    //   1.58..2.15 s: Note 3 = A4 +25 ct
    std::vector<float> makeSyntheticVocalPhrase (double sr)
    {
        const int n = static_cast<int> (sr * 2.25);
        std::vector<float> buf (static_cast<size_t> (n), 0.0f);
        double phase = 0.0;
        std::uint32_t rng = 0x5A17C0DEu;
        float prevNoise = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            if (t >= 0.05 && t < 0.65)
            {
                const double u = (t - 0.05) / 0.60;
                const double drift = -20.0 * (u - 0.5);
                const double vib = 24.0 * std::sin (2.0 * std::numbers::pi * 5.5 * (t - 0.05));
                const double hz = 329.6275569 * std::pow (2.0, (-30.0 + drift + vib) / 1200.0);
                phase += 2.0 * std::numbers::pi * hz / sr;
                const double env = 0.35 * std::min (1.0, (t - 0.05) / 0.02) * std::min (1.0, (0.65 - t) / 0.02);
                buf[static_cast<size_t> (i)] = static_cast<float> (env * (std::sin (phase) + 0.35 * std::sin (2.0 * phase)));
            }
            else if (t >= 0.70 && t < 0.84)
            {
                // High-pass filtered noise burst simulating an unvoiced sibilant ("s")
                rng = rng * 1664525u + 1013904223u;
                const float white = (static_cast<float> (rng >> 8) / 8388608.0f - 1.0f);
                const float hp = white - prevNoise;
                prevNoise = white;
                const double env = 0.14 * std::min (1.0, (t - 0.70) / 0.01) * std::min (1.0, (0.84 - t) / 0.01);
                buf[static_cast<size_t> (i)] = static_cast<float> (env * hp);
            }
            else if (t >= 0.90 && t < 1.50)
            {
                const double hz = 391.995436; // G4 exact
                phase += 2.0 * std::numbers::pi * hz / sr;
                const double env = 0.35 * std::min (1.0, (t - 0.90) / 0.02) * std::min (1.0, (1.50 - t) / 0.02);
                buf[static_cast<size_t> (i)] = static_cast<float> (env * (std::sin (phase) + 0.30 * std::sin (2.0 * phase)));
            }
            else if (t >= 1.58 && t < 2.15)
            {
                const double hz = 440.0 * std::pow (2.0, 25.0 / 1200.0); // A4 +25 ct
                phase += 2.0 * std::numbers::pi * hz / sr;
                const double env = 0.35 * std::min (1.0, (t - 1.58) / 0.02) * std::min (1.0, (2.15 - t) / 0.02);
                buf[static_cast<size_t> (i)] = static_cast<float> (env * (std::sin (phase) + 0.30 * std::sin (2.0 * phase)));
            }
        }
        return buf;
    }
}

TEST_CASE ("VP06 & VP07: Offline vocal analyzer segments vibrato notes cleanly, protects sibilants, and renders non-destructively", "[dsp][vocalPitchEditor]")
{
    constexpr double sr = 48000.0;
    const auto src = makeSyntheticVocalPhrase (sr);

    const auto analysis = analyzeVocalMono (src.data(), static_cast<int> (src.size()), sr, 440.0);
    REQUIRE_FALSE (analysis.cancelled);
    REQUIRE (analysis.frames.size() > 300);
    // Vibrato on Note 1 must NOT split it into spurious fragments: expect exactly 3 pitched notes.
    REQUIRE (analysis.notes.size() == 3);
    REQUIRE (analysis.notes[0].medianMidi == Approx (63.70f).margin (0.12f)); // E4 -30 ct
    REQUIRE (analysis.notes[1].medianMidi == Approx (67.00f).margin (0.08f)); // G4
    REQUIRE (analysis.notes[2].medianMidi == Approx (69.25f).margin (0.08f)); // A4 +25 ct
    // Sibilant burst between 0.70 s and 0.84 s must be captured in protectedSpans.
    REQUIRE_FALSE (analysis.protectedSpans.empty());

    // Edit Note 1 (+30 ct up to E4, flatten slow drift, keep vibrato 100%) and leave Note 2 untouched.
    std::vector<VocalNoteEdit> edits;
    for (size_t i = 0; i < analysis.notes.size(); ++i)
    {
        VocalNoteEdit e;
        e.startSec = analysis.notes[i].startSec;
        e.endSec = analysis.notes[i].endSec;
        e.origMedianMidi = analysis.notes[i].medianMidi;
        if (i == 0)
        {
            e.centerOffsetCents = (64.0f - analysis.notes[0].medianMidi) * 100.0f;
            e.driftCorrection = 1.0f;
            e.vibratoScale = 1.0f;
        }
        edits.push_back (e);
    }

    std::vector<float> dst (src.size(), 0.0f);
    const bool ok = renderVocalPitchEdits (src.data(), nullptr, static_cast<int> (src.size()), sr,
                                           analysis, edits, {}, dst.data(), nullptr);
    REQUIRE (ok);

    // 1) Untouched Note 2 (0.95..1.45 s) AND protected sibilant (0.72..0.82 s) are 100% BIT-IDENTICAL.
    for (int i = static_cast<int> (0.72 * sr); i < static_cast<int> (0.82 * sr); ++i)
        REQUIRE (dst[static_cast<size_t> (i)] == src[static_cast<size_t> (i)]);
    for (int i = static_cast<int> (0.95 * sr); i < static_cast<int> (1.45 * sr); ++i)
        REQUIRE (dst[static_cast<size_t> (i)] == src[static_cast<size_t> (i)]);

    // 2) Re-analyzing rendered Note 1 confirms center moved within +/-6 cents of E4 while keeping vibrato!
    const auto after = analyzeVocalMono (dst.data(), static_cast<int> (dst.size()), sr, 440.0);
    REQUIRE (after.notes.size() == 3);
    INFO ("Rendered Note 1 medianMidi = " << after.notes[0].medianMidi << ", vibratoDepth = " << after.notes[0].vibratoDepthCents);
    REQUIRE (std::abs ((after.notes[0].medianMidi - 64.0f) * 100.0f) < 6.0f);
    REQUIRE (after.notes[0].vibratoDepthCents > 10.0f);

    // 3) Re-rendering directly from raw source is 100% deterministic (zero generational resampling).
    std::vector<float> dst2 (src.size(), 0.0f);
    REQUIRE (renderVocalPitchEdits (src.data(), nullptr, static_cast<int> (src.size()), sr,
                                    analysis, edits, {}, dst2.data(), nullptr));
    REQUIRE (dst == dst2);
}

TEST_CASE ("VP07: Offline vocal analyzer and renderer respect cooperative cancellation", "[dsp][vocalPitchEditor]")
{
    constexpr double sr = 48000.0;
    const auto src = makeSyntheticVocalPhrase (sr);

    std::atomic<bool> cancel { true };
    const auto cancelledAnalysis = analyzeVocalMono (src.data(), static_cast<int> (src.size()), sr, 440.0, 0.0, 0.0, &cancel);
    REQUIRE (cancelledAnalysis.cancelled);

    const auto fullAnalysis = analyzeVocalMono (src.data(), static_cast<int> (src.size()), sr, 440.0);
    std::vector<VocalNoteEdit> edits (1);
    edits[0].startSec = fullAnalysis.notes[0].startSec;
    edits[0].endSec = fullAnalysis.notes[0].endSec;
    edits[0].origMedianMidi = fullAnalysis.notes[0].medianMidi;
    edits[0].centerOffsetCents = 100.0f;

    std::vector<float> dst (src.size(), 0.0f);
    REQUIRE_FALSE (renderVocalPitchEdits (src.data(), nullptr, static_cast<int> (src.size()), sr,
                                          fullAnalysis, edits, {}, dst.data(), nullptr, &cancel));
}

TEST_CASE ("VP16-VP18 & VP20: Stage C timing stretch, per-note gain, sibilance trim, formant shift, added vibrato, and key suggestion", "[dsp][vocalPitchEditor][stageC]")
{
    constexpr double sr = 48000.0;
    const auto src = makeSyntheticVocalPhrase (sr);
    const auto analysis = analyzeVocalMono (src.data(), static_cast<int> (src.size()), sr, 440.0);
    REQUIRE (analysis.notes.size() == 3);

    auto rmsOf = [] (const std::vector<float>& buf, int s0, int s1)
    {
        double sum = 0.0;
        const int n = std::max (1, s1 - s0);
        for (int i = s0; i < s1; ++i)
            sum += static_cast<double> (buf[static_cast<size_t> (i)]) * buf[static_cast<size_t> (i)];
        return 20.0 * std::log10 (std::max (1.0e-7, std::sqrt (sum / static_cast<double> (n))));
    };

    SECTION ("VP16: Non-destructive timing stretch lengthens note duration while preserving pitch")
    {
        std::vector<VocalNoteEdit> edits;
        for (const auto& an : analysis.notes)
        {
            VocalNoteEdit e;
            e.startSec = an.startSec;
            e.endSec = an.endSec;
            e.origMedianMidi = an.medianMidi;
            edits.push_back (e);
        }
        // Stretch Note 2 (0.90..1.50 s -> 0.85..1.56 s, ~18% longer) without shifting its pitch!
        edits[1].targetStartSec = 0.86;
        edits[1].targetEndSec = 1.56;

        std::vector<float> dst (src.size(), 0.0f);
        REQUIRE (renderVocalPitchEdits (src.data(), nullptr, static_cast<int> (src.size()), sr,
                                        analysis, edits, {}, dst.data(), nullptr));

        const auto after = analyzeVocalMono (dst.data(), static_cast<int> (dst.size()), sr, 440.0);
        REQUIRE (after.notes.size() == 3);
        const double origDur = analysis.notes[1].endSec - analysis.notes[1].startSec;
        const double newDur = after.notes[1].endSec - after.notes[1].startSec;
        INFO ("Note 2 duration: " << origDur << "s -> " << newDur << "s, pitch=" << after.notes[1].medianMidi);
        REQUIRE (newDur > origDur + 0.06);
        REQUIRE (std::abs ((after.notes[1].medianMidi - 67.0f) * 100.0f) < 6.0f);
    }

    SECTION ("VP17: Per-note gain (+/-6 dB) and independent sibilance trim (-12 dB) leave untouched notes bit-identical")
    {
        std::vector<VocalNoteEdit> edits;
        for (const auto& an : analysis.notes)
        {
            VocalNoteEdit e;
            e.startSec = an.startSec;
            e.endSec = an.endSec;
            e.origMedianMidi = an.medianMidi;
            edits.push_back (e);
        }
        edits[0].gainDb = +6.0f;
        edits[2].gainDb = -6.0f;

        VocalRenderOptions opts;
        opts.sibilanceTrimDb = -12.0f;

        std::vector<float> dst (src.size(), 0.0f);
        REQUIRE (renderVocalPitchEdits (src.data(), nullptr, static_cast<int> (src.size()), sr,
                                        analysis, edits, {}, dst.data(), nullptr, nullptr, opts));

        const double n1Diff = rmsOf (dst, static_cast<int> (0.15 * sr), static_cast<int> (0.55 * sr))
                              - rmsOf (src, static_cast<int> (0.15 * sr), static_cast<int> (0.55 * sr));
        const double n3Diff = rmsOf (dst, static_cast<int> (1.68 * sr), static_cast<int> (2.05 * sr))
                              - rmsOf (src, static_cast<int> (1.68 * sr), static_cast<int> (2.05 * sr));
        const double sibDiff = rmsOf (dst, static_cast<int> (0.72 * sr), static_cast<int> (0.82 * sr))
                               - rmsOf (src, static_cast<int> (0.72 * sr), static_cast<int> (0.82 * sr));
        INFO ("Note1 gain diff=" << n1Diff << " dB, Note3 diff=" << n3Diff << " dB, Sibilant diff=" << sibDiff << " dB");
        REQUIRE (n1Diff == Approx (6.0).margin (0.8));
        REQUIRE (n3Diff == Approx (-6.0).margin (0.8));
        REQUIRE (sibDiff < -9.0);

        // Untouched Note 2 (1.00..1.40 s) stays bit-identical!
        for (int i = static_cast<int> (1.00 * sr); i < static_cast<int> (1.40 * sr); ++i)
            REQUIRE (dst[static_cast<size_t> (i)] == src[static_cast<size_t> (i)]);
    }

    SECTION ("VP18: Offline cepstral formant shift (+5 st vs -5 st) moves spectral centroid while preserving pitch, and optional added vibrato activates cleanly")
    {
        // Rich multi-harmonic tone at G4 (392 Hz, harmonics 1..10) so formant tilt/shift is measurable.
        const int n = static_cast<int> (sr * 1.2);
        std::vector<float> rich (static_cast<size_t> (n), 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            if (t >= 0.1 && t < 1.1)
            {
                double s = 0.0;
                for (int h = 1; h <= 10; ++h)
                {
                    const double hz = 392.0 * h;
                    // Formant peak around 1200 Hz
                    const double env = 1.0 / (1.0 + std::pow ((hz - 1200.0) / 450.0, 2.0));
                    s += env * std::sin (2.0 * std::numbers::pi * hz * t);
                }
                const double win = std::min (1.0, (t - 0.1) / 0.02) * std::min (1.0, (1.1 - t) / 0.02);
                rich[static_cast<size_t> (i)] = static_cast<float> (0.18 * win * s);
            }
        }
        const auto an = analyzeVocalMono (rich.data(), n, sr, 440.0);
        REQUIRE (an.notes.size() == 1);

        auto renderWithFormant = [&] (float shiftSt, float addVibCents)
        {
            std::vector<VocalNoteEdit> e (1);
            e[0].startSec = an.notes[0].startSec;
            e[0].endSec = an.notes[0].endSec;
            e[0].origMedianMidi = an.notes[0].medianMidi;
            e[0].formantShiftSt = shiftSt;
            e[0].addedVibratoCents = addVibCents;
            e[0].addedVibratoHz = 5.5f;
            std::vector<float> out (static_cast<size_t> (n), 0.0f);
            REQUIRE (renderVocalPitchEdits (rich.data(), nullptr, n, sr, an, e, {}, out.data(), nullptr));
            return out;
        };

        auto hfRatioOf = [&] (const std::vector<float>& buf)
        {
            double tot = 0.0, hf = 0.0;
            const int a = static_cast<int> (0.3 * sr), b = static_cast<int> (0.9 * sr);
            for (int i = a + 1; i < b; ++i)
            {
                const double x = buf[static_cast<size_t> (i)];
                const double d = x - buf[static_cast<size_t> (i - 1)];
                tot += x * x;
                hf += d * d;
            }
            return hf / std::max (1.0e-12, tot);
        };

        const auto upFmt = renderWithFormant (+5.0f, 0.0f);
        const auto dnFmt = renderWithFormant (-5.0f, 0.0f);
        const double hfUp = hfRatioOf (upFmt);
        const double hfDn = hfRatioOf (dnFmt);
        INFO ("Formant +5 st HF ratio=" << hfUp << " vs -5 st HF ratio=" << hfDn);
        REQUIRE (hfUp > hfDn * 1.15);

        // Fundamental pitch remains G4 exact on both formant-shifted renders
        PitchDetector det;
        det.prepare (sr, 65.0);
        const auto pUp = det.analyze (upFmt.data() + static_cast<int> (0.45 * sr), 8192, 440.0);
        REQUIRE (pUp.valid);
        REQUIRE (pUp.midiNote == 67);
        REQUIRE (std::abs (pUp.cents) < 5.0);

        // Optional added vibrato (25 ct at 5.5 Hz) creates genuine measurable vibrato on a straight tone
        const auto withVib = renderWithFormant (0.0f, 25.0f);
        const auto vibAn = analyzeVocalMono (withVib.data(), n, sr, 440.0);
        REQUIRE (vibAn.notes.size() == 1);
        INFO ("Added vibrato measured depth=" << vibAn.notes[0].vibratoDepthCents << " ct");
        REQUIRE (vibAn.notes[0].vibratoDepthCents > 12.0f);
    }

    SECTION ("VP20: Non-destructive Key Suggestion identifies G major accurately from vocal notes")
    {
        VocalAnalysisResult gMaj;
        gMaj.notes = {
            { 1, 0.0, 0.6, 67.0f, 0, 0, 0, 0, 0.95f, -14.0f }, // G4
            { 2, 0.6, 1.1, 71.0f, 0, 0, 0, 0, 0.92f, -15.0f }, // B4
            { 3, 1.1, 1.7, 74.0f, 0, 0, 0, 0, 0.94f, -14.0f }, // D5
            { 4, 1.7, 2.1, 66.0f, 0, 0, 0, 0, 0.90f, -16.0f }, // F#4
            { 5, 2.1, 2.9, 67.0f, 0, 0, 0, 0, 0.96f, -13.0f }  // G4
        };
        const auto sk = suggestVocalKey (gMaj);
        REQUIRE (sk.valid);
        REQUIRE (sk.tonic == 7);     // G
        REQUIRE (sk.modeIndex == 0); // Major
        REQUIRE (sk.confidence > 0.70f);
    }

    SECTION ("v5.1: Custom A4 reference (430/440/450 Hz) shifts analyzed MIDI cents consistently and curve anchors render cleanly")
    {
        constexpr double sr = 48000.0;
        const int n = static_cast<int> (sr * 1.0);
        std::vector<float> tone (static_cast<size_t> (n), 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            if (t >= 0.1 && t < 0.9)
            {
                const double win = std::min (1.0, (t - 0.1) / 0.02) * std::min (1.0, (0.9 - t) / 0.02);
                tone[static_cast<size_t> (i)] = static_cast<float> (0.30 * win * std::sin (2.0 * std::numbers::pi * 440.0 * t));
            }
        }
        const auto an430 = analyzeVocalMono (tone.data(), n, sr, 430.0);
        const auto an440 = analyzeVocalMono (tone.data(), n, sr, 440.0);
        const auto an450 = analyzeVocalMono (tone.data(), n, sr, 450.0);
        REQUIRE (an430.notes.size() == 1);
        REQUIRE (an440.notes.size() == 1);
        REQUIRE (an450.notes.size() == 1);
        CHECK (an440.notes[0].medianMidi == Approx (69.0f).margin (0.05f));
        CHECK (an430.notes[0].medianMidi > an440.notes[0].medianMidi + 0.30f);
        CHECK (an450.notes[0].medianMidi < an440.notes[0].medianMidi - 0.30f);

        // Curve anchors bend the pitch non-destructively while keeping raw source untouched
        std::vector<VocalNoteEdit> edits (1);
        edits[0].startSec = an440.notes[0].startSec;
        edits[0].endSec = an440.notes[0].endSec;
        edits[0].origMedianMidi = an440.notes[0].medianMidi;
        edits[0].curveAnchors = { { 0.25, 69.0f }, { 0.55, 70.0f }, { 0.80, 70.0f } };

        std::vector<float> rendered (tone.size(), 0.0f);
        REQUIRE (renderVocalPitchEdits (tone.data(), nullptr, n, sr, an440, edits, {}, rendered.data(), nullptr));
        PitchDetector det;
        det.prepare (sr, 65.0);
        const auto pLate = det.analyze (rendered.data() + static_cast<int> (0.62 * sr), 8192, 440.0);
        REQUIRE (pLate.valid);
        CHECK (pLate.midiNote == 70); // Bent up +100 ct from A4 to Bb4
    }
}
