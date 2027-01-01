#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Space.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;

namespace
{
    constexpr double sr = 48000.0;

    std::unique_ptr<Effect> make (EffectType type, const std::vector<std::pair<int, float>>& params = {})
    {
        auto fx = createEffect (type);
        const auto& specs = paramSpecs (type);
        for (size_t i = 0; i < specs.size(); ++i)
            fx->setParam (static_cast<int> (i), specs[i].defaultValue);
        for (const auto& [index, value] : params)
            fx->setParam (index, value);
        fx->prepare (sr, 512);
        return fx;
    }

    struct Stereo { std::vector<float> l, r; };

    /** Feeds `input` (mono, both sides) then silence, in 512-sample blocks, for `seconds` in all. */
    Stereo run (Effect& fx, const std::vector<float>& input, double seconds, double bpm = 120.0)
    {
        const auto n = static_cast<size_t> (seconds * sr);
        Stereo s { std::vector<float> (n, 0.0f), std::vector<float> (n, 0.0f) };
        for (size_t i = 0; i < std::min (n, input.size()); ++i)
            s.l[i] = s.r[i] = input[i];
        for (size_t i = 0; i < n; i += 512)
            fx.process (s.l.data() + i, s.r.data() + i, static_cast<int> (std::min<size_t> (512, n - i)), nullptr, nullptr, bpm);
        return s;
    }

    std::vector<float> impulse() { return { 1.0f }; }

    /** Energy in dB of a 20 ms window starting at `start` seconds. */
    double windowDb (const Stereo& s, double start)
    {
        const auto a = static_cast<size_t> (start * sr), b = std::min (s.l.size(), a + static_cast<size_t> (0.02 * sr));
        double e = 1.0e-20;
        for (size_t i = a; i < b; ++i)
            e += static_cast<double> (s.l[i]) * s.l[i] + static_cast<double> (s.r[i]) * s.r[i];
        return 10.0 * std::log10 (e);
    }

    /** Time for the tail to fall 60 dB, from the slope between 0.15 s and 0.15 + span. */
    double rt60 (const Stereo& s, double span)
    {
        const auto drop = windowDb (s, 0.15) - windowDb (s, 0.15 + span);
        return span * 60.0 / std::max (drop, 1.0e-6);
    }

    bool allFinite (const Stereo& s)
    {
        return std::all_of (s.l.begin(), s.l.end(), [] (float x) { return std::isfinite (x) && std::fabs (x) < 8.0f; })
            && std::all_of (s.r.begin(), s.r.end(), [] (float x) { return std::isfinite (x) && std::fabs (x) < 8.0f; });
    }
}

TEST_CASE ("Choice parameters name their entries", "[dsp][space]")
{
    const auto& type = space::specs()[space::typeIndex];
    CHECK (choiceCount (type) == 6);
    CHECK (choiceName (type, 0.0f) == "Room");
    CHECK (choiceName (type, 3.0f) == "Hall");
    CHECK (choiceName (type, 5.4f) == "Ambience");
    CHECK (choiceName (type, 99.0f) == "Ambience");
    CHECK (choiceName (type, -3.0f) == "Room");
    CHECK (choiceCount (space::specs()[space::decayIndex]) == 0);
    CHECK (choiceName (space::specs()[space::decayIndex], 1.0f).empty());
    CHECK (choiceName (echo::specs()[echo::characterIndex], 3.0f) == "Lo-fi");
    CHECK (static_cast<int> (type.max) + 1 == choiceCount (type));
    CHECK (static_cast<int> (echo::specs()[echo::modeIndex].max) + 1 == choiceCount (echo::specs()[echo::modeIndex]));
}

TEST_CASE ("Space and Echo are registered with stable ids", "[dsp][space]")
{
    CHECK (effectTypeFromString ("spaceReverb") == EffectType::spaceReverb);
    CHECK (effectTypeFromString ("echoDelay") == EffectType::echoDelay);
    CHECK (std::string (displayName (EffectType::spaceReverb)) == "Mr Space reverb");
    CHECK (std::string (displayName (EffectType::echoDelay)) == "Mr Echo delay");
    CHECK (supportsSidechain (EffectType::spaceReverb));
    CHECK (supportsSidechain (EffectType::echoDelay));
    for (auto type : { EffectType::spaceReverb, EffectType::echoDelay })
    {
        const auto& specs = paramSpecs (type);
        REQUIRE (static_cast<int> (specs.size()) <= maxParams);
        std::set<std::string> ids;
        for (const auto& s : specs)
        {
            ids.insert (s.id);
            CHECK (s.defaultValue >= s.min);
            CHECK (s.defaultValue <= s.max);
        }
        CHECK (ids.size() == specs.size());
    }
}

TEST_CASE ("Space reverb tail follows the decay setting", "[dsp][space]")
{
    for (int type = 0; type <= 5; ++type)
    {
        INFO ("type " << type);
        auto shortTail = make (EffectType::spaceReverb, { { space::typeIndex, static_cast<float> (type) }, { space::decayIndex, 1.0f },
                                                          { space::mixIndex, 1.0f }, { space::preDelayIndex, 0.0f } });
        auto longTail = make (EffectType::spaceReverb, { { space::typeIndex, static_cast<float> (type) }, { space::decayIndex, 3.0f },
                                                         { space::mixIndex, 1.0f }, { space::preDelayIndex, 0.0f } });
        const auto a = run (*shortTail, impulse(), 2.0), b = run (*longTail, impulse(), 2.0);
        REQUIRE (allFinite (a));
        REQUIRE (allFinite (b));
        const auto rtA = rt60 (a, 0.3), rtB = rt60 (b, 0.6);
        CHECK (rtA == Approx (1.0).epsilon (0.45));
        CHECK (rtB == Approx (3.0).epsilon (0.45));
        CHECK (rtB > rtA * 1.8);
    }
}

TEST_CASE ("Space reverb stays stable at the longest decay", "[dsp][space]")
{
    std::vector<float> noise (static_cast<size_t> (sr));
    unsigned seed = 1;
    for (auto& x : noise) { seed = seed * 1664525u + 1013904223u; x = static_cast<float> (seed >> 8) / 16777216.0f - 0.5f; }
    for (int type = 0; type <= 5; ++type)
    {
        auto fx = make (EffectType::spaceReverb, { { space::typeIndex, static_cast<float> (type) }, { space::decayIndex, 12.0f },
                                                   { space::modulationIndex, 1.0f }, { space::mixIndex, 1.0f } });
        CHECK (allFinite (run (*fx, noise, 4.0)));
    }
}

TEST_CASE ("Space reverb controls", "[dsp][space]")
{
    SECTION ("mix 0 is the dry signal")
    {
        auto fx = make (EffectType::spaceReverb, { { space::mixIndex, 0.0f } });
        const auto s = run (*fx, impulse(), 0.2);
        CHECK (s.l[0] == Approx (1.0f));
        CHECK (std::fabs (s.l[2000]) < 1.0e-6f);
    }
    SECTION ("pre-delay holds the start of the tail back")
    {
        auto fx = make (EffectType::spaceReverb, { { space::mixIndex, 1.0f }, { space::preDelayIndex, 100.0f }, { space::typeIndex, 3.0f } });
        const auto s = run (*fx, impulse(), 0.3);
        CHECK (windowDb (s, 0.0) < -120.0);
        CHECK (windowDb (s, 0.15) > -60.0);
    }
    SECTION ("width 0 makes the reverb mono")
    {
        auto fx = make (EffectType::spaceReverb, { { space::mixIndex, 1.0f }, { space::widthIndex, 0.0f } });
        const auto s = run (*fx, impulse(), 0.5);
        double diff = 0.0, sum = 0.0;
        for (size_t i = 0; i < s.l.size(); ++i) { diff += std::fabs (s.l[i] - s.r[i]); sum += std::fabs (s.l[i]); }
        CHECK (diff < sum * 1.0e-4);
        CHECK (sum > 0.01);
    }
    SECTION ("duck lowers the reverb while the key is loud")
    {
        std::vector<float> tone (static_cast<size_t> (sr));
        for (size_t i = 0; i < tone.size(); ++i)
            tone[i] = 0.5f * static_cast<float> (std::sin (2.0 * 3.14159265358979 * 440.0 * static_cast<double> (i) / sr));
        auto open = make (EffectType::spaceReverb, { { space::mixIndex, 1.0f } });
        auto ducked = make (EffectType::spaceReverb, { { space::mixIndex, 1.0f }, { space::duckIndex, -12.0f } });
        const auto a = run (*open, tone, 1.0), b = run (*ducked, tone, 1.0);
        CHECK (windowDb (b, 0.8) < windowDb (a, 0.8) - 8.0);
        CHECK (ducked->gainReductionDb() < -8.0f);
    }
}

TEST_CASE ("Echo times follow sync, offset and free settings", "[dsp][echo]")
{
    std::vector<float> v;
    for (const auto& s : echo::specs())
        v.push_back (s.defaultValue);
    v[echo::syncIndex] = 1.0f;
    v[echo::beatsLeftIndex] = 0.5f;
    v[echo::beatsRightIndex] = 0.75f;
    v[echo::offsetRightIndex] = 10.0f;
    auto t = echo::times (v.data(), v.size(), 120.0);
    CHECK (t.left == Approx (0.25));
    CHECK (t.right == Approx (0.385));
    v[echo::syncIndex] = 0.0f;
    v[echo::msLeftIndex] = 95.0f;
    v[echo::msRightIndex] = 45.0f;
    t = echo::times (v.data(), v.size(), 120.0);
    CHECK (t.left == Approx (0.095));
    CHECK (t.right == Approx (0.045));
}

TEST_CASE ("Echo delay modes", "[dsp][echo]")
{
    const auto at = [] (double seconds) { return static_cast<size_t> (seconds * sr); };
    SECTION ("mono: echoes at the set time, both sides, fading with feedback")
    {
        auto fx = make (EffectType::echoDelay, { { echo::modeIndex, 0.0f }, { echo::syncIndex, 0.0f }, { echo::msLeftIndex, 100.0f },
                                                 { echo::feedbackIndex, 0.5f }, { echo::mixIndex, 1.0f }, { echo::modulationIndex, 0.0f } });
        const auto s = run (*fx, impulse(), 0.5);
        const auto peakNear = [&s] (size_t centre) { float p = 0.0f; for (size_t i = centre - 40; i < centre + 40; ++i) p = std::max (p, std::fabs (s.l[i])); return p; };
        CHECK (peakNear (at (0.1)) > 0.8f);
        CHECK (peakNear (at (0.2)) == Approx (peakNear (at (0.1)) * 0.5f).margin (0.08));
        CHECK (std::fabs (s.l[at (0.1)] - s.r[at (0.1)]) < 1.0e-5f);
        CHECK (std::fabs (s.l[at (0.05)]) < 1.0e-5f);
    }
    SECTION ("ping-pong: first repeat on the left, the next on the right")
    {
        auto fx = make (EffectType::echoDelay, { { echo::modeIndex, 2.0f }, { echo::syncIndex, 0.0f }, { echo::msLeftIndex, 100.0f },
                                                 { echo::msRightIndex, 100.0f }, { echo::feedbackIndex, 0.6f }, { echo::mixIndex, 1.0f },
                                                 { echo::modulationIndex, 0.0f } });
        const auto s = run (*fx, impulse(), 0.5);
        const auto energy = [] (const std::vector<float>& x, size_t a, size_t b) { double e = 0; for (size_t i = a; i < b; ++i) e += x[i] * x[i]; return e; };
        CHECK (energy (s.l, at (0.09), at (0.11)) > 10.0 * energy (s.r, at (0.09), at (0.11)));
        CHECK (energy (s.r, at (0.19), at (0.21)) > 10.0 * energy (s.l, at (0.19), at (0.21)));
    }
    SECTION ("doubler: no repeats, two shifted copies")
    {
        auto fx = make (EffectType::echoDelay, { { echo::modeIndex, 3.0f }, { echo::syncIndex, 0.0f }, { echo::msLeftIndex, 14.0f },
                                                 { echo::msRightIndex, 26.0f }, { echo::feedbackIndex, 0.9f }, { echo::mixIndex, 1.0f } });
        const auto s = run (*fx, impulse(), 0.5);
        double late = 0.0;
        for (size_t i = at (0.1); i < s.l.size(); ++i)
            late += std::fabs (s.l[i]) + std::fabs (s.r[i]);
        CHECK (late < 1.0e-4);
    }
    SECTION ("every character stays bounded at full feedback and drive")
    {
        std::vector<float> loud (static_cast<size_t> (sr / 2), 0.0f);
        for (size_t i = 0; i < loud.size(); ++i)
            loud[i] = 0.9f * static_cast<float> (std::sin (2.0 * 3.14159265358979 * 220.0 * static_cast<double> (i) / sr));
        for (int character = 0; character <= 3; ++character)
            for (int mode = 0; mode <= 3; ++mode)
            {
                INFO ("mode " << mode << " character " << character);
                auto fx = make (EffectType::echoDelay, { { echo::modeIndex, static_cast<float> (mode) }, { echo::characterIndex, static_cast<float> (character) },
                                                         { echo::feedbackIndex, 0.95f }, { echo::saturationIndex, 1.0f }, { echo::modulationIndex, 1.0f },
                                                         { echo::mixIndex, 1.0f } });
                CHECK (allFinite (run (*fx, loud, 3.0)));
            }
    }
}

TEST_CASE ("Return-bus presets are complete and linked", "[dsp][space][presets]")
{
    CHECK (builtInPresets (EffectType::spaceReverb).size() == 16);
    CHECK (builtInPresets (EffectType::echoDelay).size() == 10);
    int throws = 0;
    for (auto type : { EffectType::spaceReverb, EffectType::echoDelay })
        for (const auto& p : builtInPresets (type))
        {
            INFO (p.id);
            CHECK_FALSE (p.description.empty());
            CHECK (p.description.find ("\xe2\x80\x94") == std::string::npos);
            for (const auto& [id, value] : p.params)
            {
                const int index = paramIndex (type, id);
                REQUIRE (index >= 0);
                CHECK (value >= paramSpecs (type)[static_cast<size_t> (index)].min);
                CHECK (value <= paramSpecs (type)[static_cast<size_t> (index)].max);
            }
            CHECK (valuesFor (type, p)[static_cast<size_t> (type == EffectType::spaceReverb ? space::mixIndex : echo::mixIndex)] == 1.0f);
            if (p.sendDb)
                CHECK (*p.sendDb < 0.0f);
            else
                ++throws;
            if (! p.feedsInto.empty())
            {
                EffectType target {};
                REQUIRE (findBuiltInPreset (p.feedsInto, &target) != nullptr);
                CHECK (target == EffectType::spaceReverb);
                CHECK (p.feedsIntoDb < 0.0f);
            }
        }
    CHECK (throws == 3);   // the throw delays and the snap slapback start with the send off
}

TEST_CASE ("Space mix glides smoothly and Echo blocks feedback DC across sample rates (ADR-0127)", "[dsp][space]")
{
    SECTION ("Space reverb mix step glides smoothly instead of clicking")
    {
        auto fx = make (EffectType::spaceReverb, { { space::mixIndex, 0.0f }, { space::decayIndex, 2.0f } });
        constexpr int before = 480 * 10 + 120, after = 4800;
        std::vector<float> l (before + after, 0.0f), r (before + after, 0.0f);
        for (int i = 0; i < before + after; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.4f * std::sin (2.0f * 3.14159265f * 100.0f * static_cast<float> (i) / static_cast<float> (sr));
        auto step = [&] (int from, int count) {
            for (int at = from; at < from + count; at += 512)
                fx->process (l.data() + at, r.data() + at, std::min (512, from + count - at), nullptr, nullptr, 120.0);
        };
        step (0, before);
        fx->setParam (space::mixIndex, 1.0f);
        step (before, after);

        auto biggestJump = [&] (int from, int to) {
            float j = 0.0f;
            for (int i = from + 1; i < to; ++i)
                j = std::max (j, std::fabs (l[static_cast<size_t> (i)] - l[static_cast<size_t> (i - 1)]));
            return j;
        };
        const auto steady = biggestJump (before - 960, before);
        CHECK (biggestJump (before - 1, before + 240) <= steady * 2.0f);
    }

    SECTION ("Echo feedback loop blocks DC accumulation under high feedback and drive")
    {
        auto fx = make (EffectType::echoDelay, { { echo::modeIndex, 0.0f }, { echo::syncIndex, 0.0f }, { echo::msLeftIndex, 30.0f },
                                                 { echo::feedbackIndex, 0.9f }, { echo::saturationIndex, 1.0f }, { echo::mixIndex, 1.0f } });
        std::vector<float> dcBurst (static_cast<size_t> (sr * 0.5), 0.35f);
        const auto s = run (*fx, dcBurst, 2.0);
        REQUIRE (allFinite (s));
        double sum = 0.0;
        const size_t from = static_cast<size_t> (sr * 1.0);
        for (size_t i = from; i < s.l.size(); ++i)
            sum += s.l[i];
        const double meanDc = std::abs (sum / static_cast<double> (s.l.size() - from));
        CHECK (meanDc < 0.01);
    }

    SECTION ("Space Spring and Echo Lo-fi stay bounded at 96 kHz and 192 kHz")
    {
        for (const double rate : { 96000.0, 192000.0 })
        {
            auto spring = createEffect (EffectType::spaceReverb);
            spring->setParam (space::typeIndex, 4.0f);   // Spring
            spring->setParam (space::mixIndex, 1.0f);
            spring->prepare (rate, 512);
            auto lofi = createEffect (EffectType::echoDelay);
            lofi->setParam (echo::characterIndex, 3.0f);   // Lo-fi
            lofi->setParam (echo::feedbackIndex, 0.8f);
            lofi->setParam (echo::mixIndex, 1.0f);
            lofi->prepare (rate, 512);

            const auto n = static_cast<size_t> (rate * 0.25);
            std::vector<float> l (n, 0.0f), r (n, 0.0f);
            l[0] = r[0] = 0.8f;
            for (size_t at = 0; at < n; at += 512)
            {
                const auto len = static_cast<int> (std::min<size_t> (512, n - at));
                spring->process (l.data() + at, r.data() + at, len, nullptr, nullptr, 120.0);
                lofi->process (l.data() + at, r.data() + at, len, nullptr, nullptr, 120.0);
            }
            CHECK (allFinite ({ l, r }));
        }
    }
}
