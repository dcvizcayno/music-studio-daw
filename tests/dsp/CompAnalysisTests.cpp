#include <ms/dsp/CompAnalysis.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

using namespace ms::dsp;

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    std::vector<float> makeTone (size_t n, double sr, double hz, float amp, float noiseAmp = 0.0f, bool clipMiddle = false)
    {
        std::vector<float> out (n, 0.0f);
        std::uint32_t rng = 0x12345678u;
        auto nextNoise = [&rng] () -> float
        {
            rng = rng * 1664525u + 1013904223u;
            return (static_cast<float> ((rng >> 8) & 0xFFFFu) / 32768.0f) - 1.0f;
        };
        for (size_t i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            float s = amp * static_cast<float> (std::sin (2.0 * kPi * hz * t)) + noiseAmp * nextNoise();
            if (clipMiddle && i >= n / 3 && i < n / 2)
                s = std::clamp (s * 4.5f, -1.0f, 1.0f);
            out[i] = s;
        }
        return out;
    }

    std::vector<float> makeSlide (size_t n, double sr, double startHz, double endHz, float amp)
    {
        std::vector<float> out (n, 0.0f);
        double phase = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double frac = static_cast<double> (i) / static_cast<double> (std::max<size_t> (1, n - 1));
            const double hz = startHz * std::pow (endHz / startHz, frac);
            phase += 2.0 * kPi * hz / sr;
            out[i] = amp * static_cast<float> (std::sin (phase));
        }
        return out;
    }

    std::vector<float> makeSpoken (size_t n, float amp)
    {
        std::vector<float> out (n, 0.0f);
        std::uint32_t rng = 0x9E3779B9u;
        for (size_t i = 0; i < n; ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const float white = (static_cast<float> ((rng >> 8) & 0xFFFFu) / 32768.0f) - 1.0f;
            // Speech-like syllable bursts (broadband unvoiced consonant/rap energy)
            const float burst = ((i / 2400) % 2 == 0) ? amp : amp * 0.05f;
            out[i] = white * burst;
        }
        return out;
    }
}

TEST_CASE ("P3-D02: Comp Assistant compares clipped word, clean alternative, expressive slide, spoken line, ties, locks and exclusions",
           "[p3-d02][p3-f02][comp]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const double bpm = 120.0;   // 0.5 s per beat -> 2 beats = 1.0 s
        const size_t phraseN = static_cast<size_t> (std::llround (sr * 1.0));
        const CompPhraseRange ph { 0.0, 2.0, "Phrase 1" };

        // 1. Clipped take vs clean alternative vs noisy take
        CompTakeSnapshot tClip { 1, "Take 1", makeTone (phraseN, sr, 261.63, 0.45f, 0.002f, true), false };
        CompTakeSnapshot tClean { 2, "Take 2", makeTone (phraseN, sr, 261.63, 0.45f, 0.001f, false), false };
        CompTakeSnapshot tNoisy { 3, "Take 3", makeTone (phraseN, sr, 261.63, 0.45f, 0.08f, false), false };

        const auto sug = analyzeCompPhrase (ph, { tClip, tClean, tNoisy }, 1, false, 0.0, 2.0, sr, bpm);
        CHECK (sug.suggestedTakeId == 2);
        CHECK_FALSE (sug.isTie);
        CHECK_FALSE (sug.needsRetake);
        REQUIRE (sug.reasons.size() >= 1);
        CHECK (sug.reasons.size() <= 2);
        CHECK (sug.reasons[0] == "Avoids clipping");

        // 2. Exclusions: exclude Take 2 -> must never recommend Take 2
        CompTakeSnapshot tCleanExcl = tClean;
        tCleanExcl.excluded = true;
        const auto afterExcl = analyzeCompPhrase (ph, { tClip, tCleanExcl, tNoisy }, 1, false, 0.0, 2.0, sr, bpm);
        CHECK (afterExcl.suggestedTakeId == 3);

        // 3. Locked phrase: rerunning suggestions preserves currentTakeId (Take 1) unconditionally
        const auto locked = analyzeCompPhrase (ph, { tClip, tClean, tNoisy }, 1, true, 0.0, 2.0, sr, bpm);
        CHECK (locked.locked);
        CHECK (locked.suggestedTakeId == 1);

        // 4. Tie handling: two near-identical clean takes keep currentTakeId
        CompTakeSnapshot tTieA { 10, "Take A", makeTone (phraseN, sr, 261.63, 0.45f, 0.001f, false), false };
        CompTakeSnapshot tTieB { 11, "Take B", makeTone (phraseN, sr, 261.63, 0.455f, 0.001f, false), false };
        const auto tie = analyzeCompPhrase (ph, { tTieA, tTieB }, 10, false, 0.0, 2.0, sr, bpm);
        CHECK (tie.suggestedTakeId == 10);

        // 5. Expressive slide (C4 -> E4 smooth glide) must NOT be penalized
        CompTakeSnapshot tSlide { 20, "Slide", makeSlide (phraseN, sr, 261.63, 329.63, 0.45f), false };
        const auto slideSug = analyzeCompPhrase (ph, { tSlide, tClip }, 20, false, 0.0, 2.0, sr, bpm);
        CHECK (slideSug.suggestedTakeId == 20);
        REQUIRE (slideSug.candidates.size() == 2);
        CHECK (slideSug.candidates[0].isExpressiveSlide);
        CHECK (slideSug.candidates[0].pitchInstabilityCents == 0.0f);

        // 6. Spoken / rap line (unvoiced broadband) must NOT be penalized for pitch
        CompTakeSnapshot tSpoken { 30, "Spoken", makeSpoken (phraseN, 0.45f), false };
        const auto spokenSug = analyzeCompPhrase (ph, { tSpoken, tClip }, 30, false, 0.0, 2.0, sr, bpm);
        CHECK (spokenSug.suggestedTakeId == 30);
        REQUIRE (spokenSug.candidates.size() == 2);
        CHECK (spokenSug.candidates[0].isSpokenOrRap);

        // 7. Shared evidence for Punch Assistant (P3-F02): when EVERY take clips on one word,
        //    flag needsRetake and narrow the punch range around that clipped word!
        CompTakeSnapshot tClip2 = tClip;
        tClip2.takeId = 4;
        const auto allClip = analyzeCompPhrase (ph, { tClip, tClip2 }, 1, false, 0.0, 2.0, sr, bpm);
        CHECK (allClip.needsRetake);
        CHECK (allClip.suggestedPunchFromBeat >= ph.fromBeat);
        CHECK (allClip.suggestedPunchToBeat <= ph.toBeat);
        CHECK (allClip.suggestedPunchToBeat > allClip.suggestedPunchFromBeat);
        CHECK ((allClip.suggestedPunchToBeat - allClip.suggestedPunchFromBeat) < (ph.toBeat - ph.fromBeat));
    }
}

TEST_CASE ("P3-D02: Phrase detection splits timeline on quiet breath valleys without stretching audio",
           "[p3-d02][comp]")
{
    const double sr = 48000.0;
    const double bpm = 120.0;   // 4 seconds = 8 beats
    const size_t n = static_cast<size_t> (sr * 4.0);
    std::vector<float> audio (n, 0.0f);
    // Two distinct sung phrases separated by a 0.5 s breath valley centered at 2.0 s (beat 4)
    for (size_t i = 0; i < n; ++i)
    {
        const double sec = static_cast<double> (i) / sr;
        if ((sec >= 0.2 && sec <= 1.7) || (sec >= 2.3 && sec <= 3.8))
            audio[i] = 0.4f * static_cast<float> (std::sin (2.0 * kPi * 300.0 * sec));
    }
    CompTakeSnapshot tk { 1, "Take 1", std::move (audio), false };
    const auto phrases = detectCompPhrases ({ tk }, 0.0, 8.0, sr, bpm);
    REQUIRE (phrases.size() == 2);
    CHECK (phrases[0].fromBeat == 0.0);
    CHECK (phrases[0].toBeat > 3.2);
    CHECK (phrases[0].toBeat < 4.8);
    CHECK (phrases[1].fromBeat == phrases[0].toBeat);
    CHECK (phrases[1].toBeat == 8.0);
}
