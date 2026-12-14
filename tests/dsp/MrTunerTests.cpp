#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrTuner.h>
#include <ms/dsp/PitchDetector.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;

namespace
{
    void feedSine (Effect& fx, double sr, double freqHz, float peakAmp, int totalSamples, int blockSize)
    {
        std::vector<float> l (static_cast<size_t> (blockSize)), r (static_cast<size_t> (blockSize));
        double phase = 0.0;
        const double inc = 2.0 * std::numbers::pi * freqHz / sr;
        int done = 0;
        while (done < totalSamples)
        {
            const int n = std::min (blockSize, totalSamples - done);
            for (int i = 0; i < n; ++i)
            {
                const float s = peakAmp * static_cast<float> (std::sin (phase));
                l[static_cast<size_t> (i)] = s;
                r[static_cast<size_t> (i)] = s;
                phase += inc;
            }
            fx.process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
            done += n;
        }
    }
}

TEST_CASE ("PRE-02: All 21 built-in effects have unique immutable IDs and Mr Tuner is registered cleanly (ADR-0135)", "[dsp][mrTuner]")
{
    REQUIRE (allEffectTypes.size() == 21);
    std::set<std::string> ids;
    for (const auto t : allEffectTypes)
    {
        const std::string id = toString (t);
        REQUIRE (! id.empty());
        REQUIRE (ids.insert (id).second);
        REQUIRE (effectTypeFromString (id) == t);
        REQUIRE (displayName (t) != nullptr);
        REQUIRE (std::string (displayName (t)).size() > 0);
        auto inst = createEffect (t);
        REQUIRE (inst != nullptr);
        REQUIRE (inst->type() == t);
    }

    CHECK (effectTypeFromString ("mrTuner") == EffectType::mrTuner);
    CHECK (std::string (toString (EffectType::mrTuner)) == "mrTuner");
    CHECK (std::string (displayName (EffectType::mrTuner)) == "Mr Tuner");
    CHECK_FALSE (supportsSidechain (EffectType::mrTuner));

    const auto& specs = paramSpecs (EffectType::mrTuner);
    REQUIRE (specs.size() == 2);
    CHECK (paramIndex (EffectType::mrTuner, "refHz") == mrTuner::refHzIndex);
    CHECK (paramIndex (EffectType::mrTuner, "mute") == mrTuner::muteIndex);
    CHECK (specs[mrTuner::refHzIndex].min == Approx (430.0f));
    CHECK (specs[mrTuner::refHzIndex].max == Approx (450.0f));
    CHECK (specs[mrTuner::refHzIndex].defaultValue == Approx (440.0f));
    CHECK (specs[mrTuner::muteIndex].defaultValue == Approx (0.0f));

    const auto& presets = builtInPresets (EffectType::mrTuner);
    REQUIRE (presets.size() >= 3);
}

TEST_CASE ("A1 Mr Tuner detects 55, 110, 220, 440 Hz at -18 dBFS within +/-2 cents across 44.1/48/96 kHz (ADR-0135)", "[dsp][mrTuner]")
{
    const float minus18dbfs = std::pow (10.0f, -18.0f / 20.0f);

    struct ToneCase { double hz; const char* note; int oct; };
    const ToneCase cases[] {
        { 55.0,  "A", 1 },
        { 110.0, "A", 2 },
        { 220.0, "A", 3 },
        { 440.0, "A", 4 }
    };

    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = createEffect (EffectType::mrTuner);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 512);
        CHECK (fx->latencySamples() == 0);

        PitchDetector detector;
        detector.prepare (sr);
        std::vector<float> frame (static_cast<size_t> (detector.windowSize()), 0.0f);

        for (const auto& tc : cases)
        {
            fx->reset();
            // Feed uneven block sizes (137 smp) covering 2x analysis window
            feedSine (*fx, sr, tc.hz, minus18dbfs, detector.windowSize() * 2, 137);
            const int got = mrTuner::readInput (*fx, frame.data(), detector.windowSize());
            REQUIRE (got == detector.windowSize());

            const auto r = detector.analyze (frame.data(), got, 440.0);
            REQUIRE (r.valid);
            CHECK (r.noteName == tc.note);
            CHECK (r.octave == tc.oct);
            CHECK (std::abs (r.cents) <= 2.0);
            CHECK (r.confidence > 0.85f);
        }

        // Verify signed +8 cents offset on A3 (221.02 Hz) and custom A4 reference (432 Hz)
        fx->reset();
        const double a3Plus8 = 220.0 * std::pow (2.0, 8.0 / 1200.0);
        feedSine (*fx, sr, a3Plus8, minus18dbfs, detector.windowSize() * 2, 256);
        const int gotSharp = mrTuner::readInput (*fx, frame.data(), detector.windowSize());
        const auto rSharp = detector.analyze (frame.data(), gotSharp, 440.0);
        REQUIRE (rSharp.valid);
        CHECK (rSharp.noteName == "A");
        CHECK (rSharp.octave == 3);
        CHECK (rSharp.cents == Approx (8.0).margin (1.0));

        fx->reset();
        feedSine (*fx, sr, 432.0, minus18dbfs, detector.windowSize() * 2, 256);
        const int got432 = mrTuner::readInput (*fx, frame.data(), detector.windowSize());
        const auto r432 = detector.analyze (frame.data(), got432, 432.0);
        REQUIRE (r432.valid);
        CHECK (r432.noteName == "A");
        CHECK (r432.octave == 4);
        CHECK (std::abs (r432.cents) <= 1.0);
    }
}

TEST_CASE ("A1 Mr Tuner clears stale note on silence and handles NaN/Inf safely (PRE-03, ADR-0135)", "[dsp][mrTuner]")
{
    constexpr double sr = 48000.0;
    auto fx = createEffect (EffectType::mrTuner);
    fx->prepare (sr, 512);
    PitchDetector detector;
    detector.prepare (sr);
    std::vector<float> frame (static_cast<size_t> (detector.windowSize()), 0.0f);

    // 1. Lock onto A4 440 Hz
    feedSine (*fx, sr, 440.0, 0.25f, detector.windowSize() * 2, 256);
    REQUIRE (mrTuner::readInput (*fx, frame.data(), detector.windowSize()) == detector.windowSize());
    REQUIRE (detector.analyze (frame.data(), detector.windowSize(), 440.0).valid);

    // 2. Feed silence -> stale note must clear cleanly
    std::vector<float> zeros (512, 0.0f);
    for (int b = 0; b < 16; ++b)
        fx->process (zeros.data(), zeros.data(), 512, nullptr, nullptr, 120.0);
    REQUIRE (mrTuner::readInput (*fx, frame.data(), detector.windowSize()) == detector.windowSize());
    const auto quiet = detector.analyze (frame.data(), detector.windowSize(), 440.0);
    CHECK_FALSE (quiet.valid);
    CHECK (quiet.midiNote == -1);
    CHECK (quiet.noteName.empty());

    // 3. NaN/Inf safety
    std::vector<float> badL (256, std::numeric_limits<float>::quiet_NaN());
    std::vector<float> badR (256, std::numeric_limits<float>::infinity());
    fx->process (badL.data(), badR.data(), 256, nullptr, nullptr, 120.0);
    const int got = mrTuner::readInput (*fx, frame.data(), detector.windowSize());
    const auto afterBad = detector.analyze (frame.data(), got, 440.0);
    CHECK_FALSE (afterBad.valid);
    CHECK (std::isfinite (afterBad.frequencyHz));
    CHECK (std::isfinite (afterBad.cents));
}

TEST_CASE ("A1 Mr Tuner unmuted output is bit-transparent dry passthrough and Mute fades smoothly while still tracking input (PRE-04, ADR-0135)", "[dsp][mrTuner]")
{
    constexpr double sr = 48000.0;
    auto fx = createEffect (EffectType::mrTuner);
    fx->prepare (sr, 512);
    CHECK (fx->latencySamples() == 0);

    // 1. Unmuted dry identity (0.0f exact diff)
    std::vector<float> l (512), r (512);
    for (int i = 0; i < 512; ++i)
    {
        l[static_cast<size_t> (i)] = 0.5f * std::sin (2.0f * 3.14159265f * 220.0f * i / static_cast<float> (sr));
        r[static_cast<size_t> (i)] = -0.35f * std::cos (2.0f * 3.14159265f * 330.0f * i / static_cast<float> (sr));
    }
    const auto origL = l, origR = r;
    fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
    for (int i = 0; i < 512; ++i)
    {
        REQUIRE (l[static_cast<size_t> (i)] == origL[static_cast<size_t> (i)]);
        REQUIRE (r[static_cast<size_t> (i)] == origR[static_cast<size_t> (i)]);
    }

    // 2. Enable Mute: verify smooth 5 ms ramp, full silence settled, AND pitch still detected from pre-mute input!
    fx->setParam (mrTuner::muteIndex, 1.0f);
    std::vector<float> dcL (512, 1.0f), dcR (512, 1.0f);
    fx->process (dcL.data(), dcR.data(), 512, nullptr, nullptr, 120.0);
    float maxStep = 0.0f;
    for (size_t i = 1; i < dcL.size(); ++i)
        maxStep = std::max (maxStep, std::abs (dcL[i] - dcL[i - 1]));
    CHECK (maxStep < 0.01f);                 // smooth 5 ms ramp (~1/240 = 0.0042/smp)
    CHECK (dcL.back() == 0.0f);              // fully muted after 240 samples
    CHECK (dcR.back() == 0.0f);

    // Feed 440 Hz while muted -> output stays 0.0f, but tuner still detects A4 440 Hz!
    PitchDetector detector;
    detector.prepare (sr);
    std::vector<float> frame (static_cast<size_t> (detector.windowSize()), 0.0f);
    std::vector<float> ml (512), mr (512);
    double phase = 0.0;
    const double inc = 2.0 * std::numbers::pi * 440.0 / sr;
    for (int b = 0; b < 16; ++b)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.25f * static_cast<float> (std::sin (phase));
            ml[static_cast<size_t> (i)] = s;
            mr[static_cast<size_t> (i)] = s;
            phase += inc;
        }
        fx->process (ml.data(), mr.data(), 512, nullptr, nullptr, 120.0);
        for (float v : ml)
            REQUIRE (v == 0.0f);
    }
    REQUIRE (mrTuner::readInput (*fx, frame.data(), detector.windowSize()) == detector.windowSize());
    const auto mutedRead = detector.analyze (frame.data(), detector.windowSize(), 440.0);
    REQUIRE (mutedRead.valid);
    CHECK (mutedRead.noteName == "A");
    CHECK (mutedRead.octave == 4);
    CHECK (std::abs (mutedRead.cents) <= 2.0);
}
