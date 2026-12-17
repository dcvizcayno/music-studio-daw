#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrSoother.h>
#include <ms/dsp/MrVocalStudio.h>
#include <ms/dsp/MrVocalStudioAnalysis.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <string>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;
namespace vs  = ms::dsp::mrVocalStudio;
namespace soo = ms::dsp::mrSoother;

namespace
{
    constexpr double kPi      = std::numbers::pi;
    constexpr float  kNull100 = 1.0e-5f; // -100 dBFS peak

    struct Stereo
    {
        std::vector<float> l, r;
        [[nodiscard]] size_t size() const noexcept { return l.size(); }
    };

    struct Lcg
    {
        std::uint32_t s;
        explicit Lcg (std::uint32_t seed) : s (seed) {}
        double next() noexcept
        {
            s = s * 1664525u + 1013904223u;
            return static_cast<double> (s >> 8) / 8388608.0 - 1.0;
        }
        std::uint32_t nextU32() noexcept
        {
            s = s * 1664525u + 1013904223u;
            return s;
        }
    };

    bool isPureAscii (std::string_view text) noexcept
    {
        for (const unsigned char c : text)
            if (c < 0x20 || c > 0x7E)
                return false;
        return true;
    }

    bool isPureAsciiMultiline (std::string_view text) noexcept
    {
        for (const unsigned char c : text)
            if ((c < 0x20 && c != '\n' && c != '\r' && c != '\t') || c > 0x7E)
                return false;
        return true;
    }

    bool allFinite (const std::vector<float>& v) noexcept
    {
        for (const float x : v)
            if (! std::isfinite (x))
                return false;
        return true;
    }

    float peakAbs (const std::vector<float>& v, size_t from = 0, size_t to = std::numeric_limits<size_t>::max()) noexcept
    {
        const size_t end = std::min (v.size(), to);
        float p = 0.0f;
        for (size_t i = from; i < end; ++i)
            p = std::max (p, std::fabs (v[i]));
        return p;
    }

    float rmsRange (const std::vector<float>& v, size_t from = 0, size_t to = std::numeric_limits<size_t>::max()) noexcept
    {
        const size_t end = std::min (v.size(), to);
        if (end <= from)
            return 0.0f;
        double sum = 0.0;
        for (size_t i = from; i < end; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (end - from)));
    }

    float maxAbsDiffAligned (const Stereo& processed, const Stereo& dry, int latency, size_t skip = 0) noexcept
    {
        const size_t lat = static_cast<size_t> (std::max (0, latency));
        float worst = 0.0f;
        for (size_t i = skip; i + lat < processed.size() && i < dry.size(); ++i)
        {
            worst = std::max (worst, std::fabs (processed.l[i + lat] - dry.l[i]));
            worst = std::max (worst, std::fabs (processed.r[i + lat] - dry.r[i]));
        }
        return worst;
    }

    void runBlocks (Effect& fx, Stereo& io, int block = 256, const Stereo* key = nullptr, double bpm = 120.0)
    {
        const int total = static_cast<int> (io.size());
        for (int pos = 0; pos < total; pos += block)
        {
            const int len = std::min (block, total - pos);
            const auto p = static_cast<size_t> (pos);
            fx.process (io.l.data() + pos, io.r.data() + pos, len,
                        key != nullptr ? key->l.data() + p : nullptr,
                        key != nullptr ? key->r.data() + p : nullptr,
                        bpm);
        }
    }

    Stereo makeVocalPhrase (size_t n, double sr, double f0 = 220.0, double amp = 0.18,
                            double sibilantHz = 0.0, double sibilantAmp = 0.0,
                            double resonanceHz = 0.0, double resonanceAmp = 0.0,
                            double noiseAmp = 0.0, std::uint32_t seed = 0x51A7u)
    {
        Stereo s;
        s.l.resize (n, 0.0f);
        s.r.resize (n, 0.0f);
        Lcg rng (seed);

        // Simple 2-pole resonant filter state for narrow-band sibilant bursts if requested
        double bp1 = 0.0, bp2 = 0.0;
        const double wSib = sibilantHz > 0.0 ? (2.0 * kPi * sibilantHz / sr) : 0.0;
        const double rSib = 0.96;

        for (size_t i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            // Phrase envelope: voiced syllables separated by brief dips
            const double phrasePos = std::fmod (t, 0.65);
            const bool inSyllable = phrasePos >= 0.04 && phrasePos <= 0.56;
            const double env = inSyllable ? 1.0 : 0.0;

            double v = 0.0;
            if (inSyllable)
            {
                const double vib = f0 * (1.0 + 0.008 * std::sin (2.0 * kPi * 5.2 * t));
                v = amp * (0.60 * std::sin (2.0 * kPi * vib * t)
                         + 0.28 * std::sin (2.0 * kPi * 2.0 * vib * t + 0.3)
                         + 0.14 * std::sin (2.0 * kPi * 3.0 * vib * t + 0.7)
                         + 0.06 * std::sin (2.0 * kPi * 4.0 * vib * t + 1.1));
            }
            if (resonanceHz > 0.0 && inSyllable)
                v += resonanceAmp * std::sin (2.0 * kPi * resonanceHz * t);

            // Brief sibilant burst at end of each syllable
            if (sibilantHz > 0.0)
            {
                const bool inSib = phrasePos >= 0.50 && phrasePos <= 0.58;
                const double drive = inSib ? rng.next() : 0.0;
                const double y = drive + 2.0 * rSib * std::cos (wSib) * bp1 - (rSib * rSib) * bp2;
                bp2 = bp1;
                bp1 = y;
                v += sibilantAmp * 0.06 * y;
            }
            if (noiseAmp > 0.0)
                v += noiseAmp * rng.next();

            s.l[i] = static_cast<float> (env * v + (sibilantHz > 0.0 && ! inSyllable ? 0.0 : 0.0));
            // Keep sibilant burst & noise even at syllable edges
            s.l[i] = static_cast<float> (v);
            s.r[i] = static_cast<float> (v);
        }
        return s;
    }

    Stereo makeChordProgression (size_t n, double sr, const std::vector<std::array<int, 3>>& chordsMidi)
    {
        Stereo s;
        s.l.resize (n, 0.0f);
        s.r.resize (n, 0.0f);
        const size_t perChord = std::max<size_t> (1, n / std::max<size_t> (1, chordsMidi.size()));
        for (size_t i = 0; i < n; ++i)
        {
            const size_t ci = std::min (chordsMidi.size() - 1, i / perChord);
            const double t = static_cast<double> (i) / sr;
            double v = 0.0;
            for (const int midi : chordsMidi[ci])
            {
                const double freq = 440.0 * std::pow (2.0, (static_cast<double> (midi) - 69.0) / 12.0);
                v += 0.12 * std::sin (2.0 * kPi * freq * t)
                   + 0.04 * std::sin (2.0 * kPi * 2.0 * freq * t);
            }
            s.l[i] = static_cast<float> (v);
            s.r[i] = static_cast<float> (v);
        }
        return s;
    }

    std::string findChildIdByType (const Effect& fx, std::string_view typeId)
    {
        const auto st = vs::readRackState (fx);
        for (const auto& c : st.children)
            if (c.effectType == typeId)
                return c.childId;
        return {};
    }

    int measureImpulseLatency (Effect& fx, double sr, int block = 256)
    {
        fx.prepare (sr, block);
        fx.reset();
        const int total = std::max (8192, fx.latencySamples() + 4096);
        Stereo io;
        io.l.assign (static_cast<size_t> (total), 0.0f);
        io.r.assign (static_cast<size_t> (total), 0.0f);
        const int impulseIdx = 512;
        io.l[static_cast<size_t> (impulseIdx)] = 0.8f;
        io.r[static_cast<size_t> (impulseIdx)] = 0.8f;
        runBlocks (fx, io, block);

        int peakPos = impulseIdx;
        float best = -1.0f;
        for (int i = impulseIdx; i < total; ++i)
        {
            const float a = std::fabs (io.l[static_cast<size_t> (i)]);
            if (a > best)
            {
                best = a;
                peakPos = i;
            }
        }
        return peakPos - impulseIdx;
    }
}

// =================================================================================================
// 1. Registry, 30-Param Contract, Aliases & Clean-Room Hygiene
// =================================================================================================
TEST_CASE ("Mr. Vocal Studio registration, 30 outer params, aliases and clean-room description",
           "[dsp][mrVocalStudio][vocalstudio]")
{
    CHECK (allEffectTypes.size() == 48);
    CHECK (std::string (toString (EffectType::mrVocalStudio)) == "mrVocalStudio");
    CHECK (std::string (displayName (EffectType::mrVocalStudio)) == "Mr. Vocal Studio");
    CHECK (supportsSidechain (EffectType::mrVocalStudio));
    CHECK (effectTypeFromString ("mrVocalStudio") == EffectType::mrVocalStudio);
    CHECK (effectTypeFromString ("mr_vocal_studio") == EffectType::mrVocalStudio);
    CHECK (effectTypeFromString ("native:mr_vocal_studio") == EffectType::mrVocalStudio);
    CHECK (maxParams >= vs::paramCount);

    // Description must be pure ASCII and never collide with EffectPicker's "Vintage Comp" search.
    std::string desc = describe (EffectType::mrVocalStudio);
    REQUIRE_FALSE (desc.empty());
    CHECK (isPureAscii (desc));
    std::transform (desc.begin(), desc.end(), desc.begin(),
                    [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });
    CHECK (desc.find ("comp") == std::string::npos);
    CHECK (desc.find ("vintage") == std::string::npos);

    const auto& specs = paramSpecs (EffectType::mrVocalStudio);
    REQUIRE (specs.size() == static_cast<size_t> (vs::paramCount));
    REQUIRE (specs.size() == 30);

    std::set<std::string> ids;
    for (size_t i = 0; i < specs.size(); ++i)
    {
        INFO ("param " << i << ": " << specs[i].id);
        CHECK (isPureAscii (specs[i].id));
        CHECK (isPureAscii (specs[i].name));
        CHECK (ids.insert (specs[i].id).second);
        CHECK (paramIndex (EffectType::mrVocalStudio, specs[i].id) == static_cast<int> (i));
        CHECK (specs[i].min < specs[i].max);
        CHECK (specs[i].defaultValue >= specs[i].min);
        CHECK (specs[i].defaultValue <= specs[i].max);
    }

    auto fx = createEffect (EffectType::mrVocalStudio);
    REQUIRE (fx != nullptr);
    CHECK (fx->type() == EffectType::mrVocalStudio);
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (fx->param (static_cast<int> (i)) == Approx (specs[i].defaultValue));

    const auto defState = vs::defaultRackState();
    CHECK (defState.children.size() == static_cast<size_t> (vs::defaultPopulatedSlots));
    for (const auto& c : defState.children)
        CHECK (c.bypassed);
}

// =================================================================================================
// 2. Identity, Null & Audio Integrity (Section 10 Audio Integrity Gate)
// =================================================================================================
TEST_CASE ("Mr. Vocal Studio Init & bypass null < -100 dBFS, multi-SR, irregular blocks, hostile input, ceiling and level match",
           "[dsp][mrVocalStudio][vocalstudio]")
{
    SECTION ("Init and host-bypass null against latency-aligned dry across 44.1, 48 and 96 kHz and all block sizes")
    {
        for (const double sr : { 44100.0, 48000.0, 96000.0 })
        {
            const Stereo dry = makeVocalPhrase (8192, sr, 240.0, 0.25);

            // Init dry null across every required block size
            for (const int blk : { 1, 17, 32, 64, 128, 256, 512, 1024 })
            {
                INFO ("SR=" << sr << " block=" << blk);
                auto fx = createEffect (EffectType::mrVocalStudio);
                fx->prepare (sr, std::max (blk, 64));
                Stereo io = dry;
                runBlocks (*fx, io, blk);
                REQUIRE (allFinite (io.l));
                REQUIRE (allFinite (io.r));
                const float err = maxAbsDiffAligned (io, dry, fx->latencySamples(), 256);
                CHECK (err < kNull100);
            }

            // Irregular block sequence + zero-length buffer calls
            {
                auto fx = createEffect (EffectType::mrVocalStudio);
                fx->prepare (sr, 1024);
                fx->process (nullptr, nullptr, 0, nullptr, nullptr, 120.0);
                Stereo io = dry;
                fx->process (io.l.data(), io.r.data(), 0, nullptr, nullptr, 120.0);
                const std::array<int, 7> pattern { 1, 17, 63, 129, 31, 512, 7 };
                int pos = 0;
                size_t pi = 0;
                while (pos < static_cast<int> (io.size()))
                {
                    const int len = std::min (pattern[pi++ % pattern.size()], static_cast<int> (io.size()) - pos);
                    fx->process (io.l.data() + pos, io.r.data() + pos, len, nullptr, nullptr, 120.0);
                    pos += len;
                }
                REQUIRE (allFinite (io.l));
                REQUIRE (allFinite (io.r));
                CHECK (maxAbsDiffAligned (io, dry, fx->latencySamples(), 256) < kNull100);
            }

            // Settled host bypass with active stages enabled -> null < -100 dBFS
            {
                auto fx = createEffect (EffectType::mrVocalStudio);
                fx->prepare (sr, 256);
                const auto fetId = findChildIdByType (*fx, "fetCompressor");
                REQUIRE_FALSE (fetId.empty());
                REQUIRE (vs::setChildBypass (*fx, fetId, false));
                fx->setParam (vs::inputTrimDbIndex, 6.0f);
                fx->setParam (vs::macroDriveIndex, 65.0f);
                vs::setBypass (*fx, true);
                CHECK (vs::isBypassed (*fx));

                // Settle bypass ramp then measure null
                Stereo settle = makeVocalPhrase (4096, sr, 240.0, 0.25);
                runBlocks (*fx, settle, 256);
                Stereo io = dry;
                runBlocks (*fx, io, 256);
                REQUIRE (allFinite (io.l));
                REQUIRE (allFinite (io.r));
                const float err = maxAbsDiffAligned (io, dry, fx->latencySamples(), 512);
                CHECK (err < kNull100);
            }
        }
    }

    SECTION ("NaN, Inf and subnormal inputs are sanitized to finite bounded audio")
    {
        auto fx = createEffect (EffectType::mrVocalStudio);
        fx->prepare (48000.0, 256);
        const auto eqId = findChildIdByType (*fx, "studioEq");
        const auto fetId = findChildIdByType (*fx, "fetCompressor");
        if (! eqId.empty())  vs::setChildBypass (*fx, eqId, false);
        if (! fetId.empty()) vs::setChildBypass (*fx, fetId, false);
        fx->setParam (vs::ceilingEnabledIndex, 1.0f);

        Stereo io;
        io.l.assign (1024, 0.0f);
        io.r.assign (1024, 0.0f);
        io.l[10] = std::numeric_limits<float>::quiet_NaN();
        io.r[11] = std::numeric_limits<float>::infinity();
        io.l[12] = -std::numeric_limits<float>::infinity();
        io.l[20] = 1.0e-39f; // denormal
        io.r[21] = -1.0e-39f;
        for (size_t i = 64; i < 1024; ++i)
        {
            io.l[i] = 0.2f * static_cast<float> (std::sin (2.0 * kPi * 440.0 * static_cast<double> (i) / 48000.0));
            io.r[i] = io.l[i];
        }
        runBlocks (*fx, io, 256);
        REQUIRE (allFinite (io.l));
        REQUIRE (allFinite (io.r));
        CHECK (peakAbs (io.l) < 8.0f);
        CHECK (peakAbs (io.r) < 8.0f);
    }

    SECTION ("Final ceiling bounds peak within <= 0.1 dB under hot drive")
    {
        for (const float ceilDb : { -1.0f, -3.0f })
        {
            INFO ("ceilingDb = " << ceilDb);
            auto fx = createEffect (EffectType::mrVocalStudio);
            fx->prepare (48000.0, 256);
            fx->setParam (vs::inputTrimDbIndex, 12.0f);
            fx->setParam (vs::ceilingEnabledIndex, 1.0f);
            fx->setParam (vs::ceilingDbIndex, ceilDb);

            Stereo io = makeVocalPhrase (16384, 48000.0, 300.0, 0.85);
            runBlocks (*fx, io, 256);
            REQUIRE (allFinite (io.l));
            REQUIRE (allFinite (io.r));

            const float pk = std::max (peakAbs (io.l, 1024), peakAbs (io.r, 1024));
            const float peakDb = 20.0f * std::log10 (std::max (1.0e-9f, pk));
            INFO ("measured peakDb=" << peakDb << " vs ceiling=" << ceilDb);
            CHECK (peakDb <= ceilDb + 0.1f);
        }
    }

    SECTION ("Level-matched audition is bounded to +/-6 dB and refuses silence")
    {
        auto fx = createEffect (EffectType::mrVocalStudio);
        fx->prepare (48000.0, 256);
        fx->setParam (vs::levelMatchAuditionIndex, 1.0f);

        // Silence -> refused
        Stereo silence { std::vector<float> (8192, 0.0f), std::vector<float> (8192, 0.0f) };
        runBlocks (*fx, silence, 256);
        const auto telSilent = vs::readTelemetry (*fx);
        CHECK (telSilent.levelMatchRefusedSilence);

        // Extreme +18 dB boost -> level match offset clamped within +/-6 dB
        fx->reset();
        fx->setParam (vs::inputTrimDbIndex, 18.0f);
        Stereo hot = makeVocalPhrase (24000, 48000.0, 220.0, 0.12);
        runBlocks (*fx, hot, 256);
        const auto telHot = vs::readTelemetry (*fx);
        CHECK_FALSE (telHot.levelMatchRefusedSilence);
        CHECK (std::fabs (telHot.levelMatchOffsetDb) <= 6.01f);
    }
}

// =================================================================================================
// 3. Section 4.1 Mr. Soother Nested Parity
// =================================================================================================
TEST_CASE ("Section 4.1 Mr. Soother nested child matches standalone (< -100 dBFS), handles keys, tracking, monitors and all 44 presets",
           "[dsp][mrVocalStudio][vocalstudio][sootherParity]")
{
    SECTION ("Standalone vs nested null < -100 dBFS at 44.1, 48, 96 and 192 kHz")
    {
        for (const double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            INFO ("SR=" << sr);
            auto standalone = createEffect (EffectType::mrSoother);
            auto rack = createEffect (EffectType::mrVocalStudio);
            REQUIRE (standalone != nullptr);
            REQUIRE (rack != nullptr);

            const auto sootherChildId = findChildIdByType (*rack, "mrSoother");
            REQUIRE_FALSE (sootherChildId.empty());
            // Default layout starts with 03b mrSoother bypassed
            {
                const auto st = vs::readRackState (*rack);
                bool foundBypassed = false;
                for (const auto& c : st.children)
                    if (c.childId == sootherChildId)
                        foundBypassed = c.bypassed;
                CHECK (foundBypassed);
            }

            REQUIRE (vs::setChildBypass (*rack, sootherChildId, false));
            REQUIRE (vs::applyChildPreset (*rack, sootherChildId, "mrSootherV02"));

            // Apply exact same preset onto standalone Mr. Soother
            const auto* p = findBuiltInPreset ("mrSootherV02");
            REQUIRE (p != nullptr);
            const auto vals = valuesFor (EffectType::mrSoother, *p);
            for (size_t i = 0; i < vals.size(); ++i)
                standalone->setParam (static_cast<int> (i), vals[i]);

            standalone->prepare (sr, 512);
            rack->prepare (sr, 512);
            // Commit latency configuration on both
            Stereo warm { std::vector<float> (1024, 0.0f), std::vector<float> (1024, 0.0f) };
            Stereo warm2 = warm;
            runBlocks (*standalone, warm, 512);
            runBlocks (*rack, warm2, 512);
            standalone->reset();
            rack->reset();

            CHECK (rack->latencySamples() == standalone->latencySamples());

            const Stereo in = makeVocalPhrase (16384, sr, 260.0, 0.20, 0.0, 0.0, 3200.0, 0.14);
            Stereo outStandalone = in;
            Stereo outRack = in;
            runBlocks (*standalone, outStandalone, 512);
            runBlocks (*rack, outRack, 512);

            const float diff = maxAbsDiffAligned (outRack, outStandalone, 0, 2048);
            INFO ("nested vs standalone diff = " << diff);
            CHECK (diff < kNull100);
        }
    }

    SECTION ("Bypass, depth 0, moving whistle vs fixed resonance, missing/silent external key never self-keys")
    {
        const double sr = 48000.0;
        auto rack = createEffect (EffectType::mrVocalStudio);
        const auto cid = findChildIdByType (*rack, "mrSoother");
        REQUIRE_FALSE (cid.empty());

        // Bypassed child nulls < -100 dBFS
        rack->prepare (sr, 512);
        const Stereo prog = makeVocalPhrase (16384, sr, 240.0, 0.18, 0.0, 0.0, 3400.0, 0.15);
        {
            Stereo io = prog;
            runBlocks (*rack, io, 512);
            CHECK (maxAbsDiffAligned (io, prog, rack->latencySamples(), 1024) < kNull100);
        }

        // Enabled with depth=0 -> nulls < -100 dBFS against latency-aligned dry
        REQUIRE (vs::setChildBypass (*rack, cid, false));
        REQUIRE (vs::setChildParam (*rack, cid, "depth", 0.0f));
        REQUIRE (vs::setChildParam (*rack, cid, "wetTrimDb", 0.0f));
        REQUIRE (vs::setChildParam (*rack, cid, "outDb", 0.0f));
        rack->prepare (sr, 512);
        rack->reset();
        {
            Stereo io = prog;
            runBlocks (*rack, io, 512);
            CHECK (maxAbsDiffAligned (io, prog, rack->latencySamples(), 2048) < kNull100);
        }

        // Moving whistle vs fixed resonance produces real finite attenuation
        REQUIRE (vs::setChildParam (*rack, cid, "depth", 70.0f));
        REQUIRE (vs::setChildParam (*rack, cid, "detail", 80.0f));
        REQUIRE (vs::setChildParam (*rack, cid, "maxCutDb", 6.0f));
        rack->reset();
        {
            Stereo whistle = prog;
            for (size_t i = 0; i < whistle.size(); ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const double f = 2200.0 + 2500.0 * (static_cast<double> (i) / static_cast<double> (whistle.size()));
                const float w = 0.16f * static_cast<float> (std::sin (2.0 * kPi * f * t));
                whistle.l[i] += w;
                whistle.r[i] += w;
            }
            Stereo io = whistle;
            runBlocks (*rack, io, 512);
            REQUIRE (allFinite (io.l));
            CHECK (vs::readTelemetry (*rack).sootherDeepestCutDb > 0.5f);
        }

        // External key missing (null) and silent (zeros) NEVER self-key -> null < -100 dBFS
        REQUIRE (vs::setChildParam (*rack, cid, "keyMode", 1.0f));
        REQUIRE (vs::setChildParam (*rack, cid, "depth", 80.0f));
        rack->reset();
        {
            Stereo io = prog;
            runBlocks (*rack, io, 512, nullptr);
            CHECK (maxAbsDiffAligned (io, prog, rack->latencySamples(), 2048) < kNull100);
            CHECK (vs::readTelemetry (*rack).sootherKeyStatus == soo::KeyStatus::missing);
        }
        rack->reset();
        {
            Stereo silentKey { std::vector<float> (prog.size(), 0.0f), std::vector<float> (prog.size(), 0.0f) };
            Stereo io = prog;
            runBlocks (*rack, io, 512, &silentKey);
            CHECK (maxAbsDiffAligned (io, prog, rack->latencySamples(), 2048) < kNull100);
            CHECK (vs::readTelemetry (*rack).sootherKeyStatus == soo::KeyStatus::connectedSilent);
        }
    }

    SECTION ("Tracking mode sets mrSoother child to 0-sample lowLatency and restores Mixing quality/phase on exit")
    {
        auto rack = createEffect (EffectType::mrVocalStudio);
        const auto cid = findChildIdByType (*rack, "mrSoother");
        REQUIRE_FALSE (cid.empty());
        REQUIRE (vs::setChildBypass (*rack, cid, false));
        REQUIRE (vs::setChildParam (*rack, cid, "quality", 2.0f)); // Ultra
        REQUIRE (vs::setChildParam (*rack, cid, "phase", 1.0f));   // Linear
        REQUIRE (vs::setChildParam (*rack, cid, "lowLatency", 0.0f));
        rack->prepare (48000.0, 256);

        Stereo warm { std::vector<float> (1024, 0.0f), std::vector<float> (1024, 0.0f) };
        runBlocks (*rack, warm, 256);
        const int mixingLat = rack->latencySamples();
        CHECK (mixingLat == 1024);

        // Engage Tracking mode -> mrSoother contributes 0 samples
        rack->setParam (vs::trackingModeIndex, 1.0f);
        runBlocks (*rack, warm, 256);
        CHECK (rack->latencySamples() == 0);
        const auto telTrack = vs::readTelemetry (*rack);
        CHECK (telTrack.trackingActive);
        CHECK ((telTrack.trackingSubstitutionsMask & vs::subSootherLowLatency) != 0u);

        // Exit Tracking mode -> restores Mixing quality=2, phase=1, and 1024-sample latency
        rack->setParam (vs::trackingModeIndex, 0.0f);
        runBlocks (*rack, warm, 256);
        CHECK (rack->latencySamples() == mixingLat);
        CHECK (vs::getChildParam (*rack, cid, "quality").value_or (-1.0f) == Approx (2.0f));
        CHECK (vs::getChildParam (*rack, cid, "phase").value_or (-1.0f) == Approx (1.0f));
    }

    SECTION ("Non-persisted Delta/Key/Band listen cleared on exit, A/B switch, loadState and fresh export")
    {
        auto rack = createEffect (EffectType::mrVocalStudio);
        const auto cid = findChildIdByType (*rack, "mrSoother");
        REQUIRE_FALSE (cid.empty());
        REQUIRE (vs::setChildBypass (*rack, cid, false));
        REQUIRE (vs::applyChildPreset (*rack, cid, "mrSootherV02"));
        rack->prepare (48000.0, 512);

        const Stereo prog = makeVocalPhrase (16384, 48000.0, 240.0, 0.18, 0.0, 0.0, 3200.0, 0.16);
        Stereo normalOut = prog;
        runBlocks (*rack, normalOut, 512);
        const std::string savedNormal = rack->saveState();

        // Engage Delta audition: audio differs, saveState does NOT change
        rack->reset();
        vs::setSootherAudition (*rack, cid, soo::AuditionMode::delta, 0);
        CHECK (rack->saveState() == savedNormal);
        Stereo deltaOut = prog;
        runBlocks (*rack, deltaOut, 512);
        CHECK (maxAbsDiffAligned (deltaOut, normalOut, 0, 2048) > 0.01f);

        // Clear via clearTemporaryMonitorModes -> returns to normal sound
        vs::clearTemporaryMonitorModes (*rack);
        rack->reset();
        Stereo clearedOut = prog;
        runBlocks (*rack, clearedOut, 512);
        CHECK (maxAbsDiffAligned (clearedOut, normalOut, 0, 2048) < 1.0e-4f);

        // Engage Band Listen then switch A/B -> cleared
        vs::captureAbSlot (*rack, 0);
        vs::captureAbSlot (*rack, 1);
        vs::setSootherAudition (*rack, cid, soo::AuditionMode::bandListen, 0);
        vs::switchAbSlot (*rack, 1);
        rack->reset();
        Stereo afterAb = prog;
        runBlocks (*rack, afterAb, 512);
        CHECK (maxAbsDiffAligned (afterAb, normalOut, 0, 2048) < 1.0e-4f);

        // Engage Key Listen then loadState -> cleared
        vs::setSootherAudition (*rack, cid, soo::AuditionMode::keyListen, 0);
        rack->loadState (savedNormal);
        rack->reset();
        Stereo afterLoad = prog;
        runBlocks (*rack, afterLoad, 512);
        CHECK (maxAbsDiffAligned (afterLoad, normalOut, 0, 2048) < 1.0e-4f);
    }

    SECTION ("All 44 Mr. Soother presets recall independently of parent preset, key, bypass and unrelated children")
    {
        auto rack = createEffect (EffectType::mrVocalStudio);
        const auto cid = findChildIdByType (*rack, "mrSoother");
        const auto fetId = findChildIdByType (*rack, "fetCompressor");
        REQUIRE_FALSE (cid.empty());
        REQUIRE_FALSE (fetId.empty());

        auto st = vs::readRackState (*rack);
        st.activePresetId = "mrVocalStudioV83";
        REQUIRE (vs::applyRackState (*rack, st));
        REQUIRE (vs::setChildParam (*rack, fetId, "ratio", 8.0f));
        rack->setParam (vs::manualKeyIndex, 7.0f);
        rack->setParam (vs::followSongKeyIndex, 0.0f);
        REQUIRE (vs::setChildBypass (*rack, cid, true));

        const auto& sootherBank = builtInPresets (EffectType::mrSoother);
        REQUIRE (sootherBank.size() == 44);
        for (const auto& p : sootherBank)
        {
            INFO (p.id);
            REQUIRE (vs::applyChildPreset (*rack, cid, p.id));
            const auto after = vs::readRackState (*rack);
            CHECK (after.activePresetId == "mrVocalStudioV83");
            CHECK (rack->param (vs::manualKeyIndex) == Approx (7.0f));
            CHECK (rack->param (vs::followSongKeyIndex) == Approx (0.0f));
            CHECK (vs::getChildParam (*rack, fetId, "ratio").value_or (0.0f) == Approx (8.0f));
            // Child bypass preserved
            bool childBypassed = false;
            for (const auto& c : after.children)
                if (c.childId == cid)
                    childBypassed = c.bypassed;
            CHECK (childBypassed);
        }
    }
}

// =================================================================================================
// 4. VS-01, VS-02, VS-03, VS-06, VS-07, VS-10 : Smart Vocal Analyze & Analyzer Mix
// =================================================================================================
TEST_CASE ("VS-01..03, VS-06..07, VS-10 Smart Vocal Analyze handles clean, harsh/sibilant, noisy and silent takes without accumulation",
           "[dsp][mrVocalStudio][vocalstudio][analyze]")
{
    const double sr = 48000.0;
    const size_t len = 96000; // 2.0 s

    // Silent take rejected
    {
        std::vector<float> zero (len, 0.0f);
        const auto res = vs::analyzeVocalTake (zero.data(), zero.data(), static_cast<int> (len), sr);
        CHECK_FALSE (res.valid);
        CHECK_FALSE (res.rejectionReason.empty());
    }

    // Clean take: valid, bounded trim, vocal profile populated, repeat Analyze does not double-gain
    const Stereo clean = makeVocalPhrase (len, sr, 220.0, 0.14);
    const auto cleanRes = vs::analyzeVocalTake (clean.l.data(), clean.r.data(), static_cast<int> (len), sr);
    REQUIRE (cleanRes.valid);
    CHECK (cleanRes.proposedInputTrimDb >= -12.0f);
    CHECK (cleanRes.proposedInputTrimDb <= 12.0f);
    CHECK (cleanRes.voicedMedianMidi > 40.0f);
    CHECK (cleanRes.registerConfidence > 0.1f);
    CHECK (cleanRes.correctiveCuts.size() <= 5);
    CHECK_FALSE (cleanRes.proposeSootherEnabled);

    // Repeat Analyze on same pre-rack audio yields identical proposed trim (no accumulation)
    const auto cleanRes2 = vs::analyzeVocalTake (clean.l.data(), clean.r.data(), static_cast<int> (len), sr);
    CHECK (cleanRes2.proposedInputTrimDb == Approx (cleanRes.proposedInputTrimDb).margin (1.0e-4f));

    // Harsh / sibilant take A (6.0 kHz sibilance + 2.8 kHz resonance) vs take B (9.2 kHz sibilance)
    const Stereo harshA = makeVocalPhrase (len, sr, 240.0, 0.16, 6000.0, 0.45, 2800.0, 0.14);
    const Stereo harshB = makeVocalPhrase (len, sr, 240.0, 0.16, 9200.0, 0.45, 2800.0, 0.14);
    vs::AnalyzeOptions busConflictOpts;
    busConflictOpts.vocalsBusSootherActive = true;
    const auto resA = vs::analyzeVocalTake (harshA.l.data(), harshA.r.data(), static_cast<int> (len), sr, busConflictOpts);
    const auto resB = vs::analyzeVocalTake (harshB.l.data(), harshB.r.data(), static_cast<int> (len), sr);
    REQUIRE (resA.valid);
    REQUIRE (resB.valid);
    CHECK (resA.correctiveCuts.size() <= 5);
    CHECK_FALSE (resA.proposeSootherEnabled); // ALWAYS unchecked by default per Section 4.1
    if (resA.movingResonanceDetected)
        CHECK_FALSE (resA.sootherConflictNotice.empty());
    if (resA.sibilanceDetected && resB.sibilanceDetected)
        CHECK (resB.sibilanceFreqHz > resA.sibilanceFreqHz);

    // Noisy take
    const Stereo noisy = makeVocalPhrase (len, sr, 210.0, 0.15, 0.0, 0.0, 0.0, 0.0, 0.03);
    const auto resNoisy = vs::analyzeVocalTake (noisy.l.data(), noisy.r.data(), static_cast<int> (len), sr);
    CHECK (resNoisy.valid);
    CHECK (resNoisy.noiseFloorDb > cleanRes.noiseFloorDb);

    // VS-10 Analyzer Mix: 0% restores exact baseline, 100% reaches proposal, no accumulation or duplicate bands
    auto rack = createEffect (EffectType::mrVocalStudio);
    const auto baseline = vs::readRackState (*rack);
    std::array<float, vs::paramCount> baselineOuter {};
    for (int i = 0; i < vs::paramCount; ++i)
        baselineOuter[static_cast<size_t> (i)] = rack->param (i);

    vs::AnalysisApplySelection sel;
    std::array<float, vs::paramCount> out0 {}, out50 {}, out100 {}, outBack0 {};
    const auto st0    = vs::buildAnalysisBlendedState (baseline, baselineOuter, resA, 0.0f, sel, out0);
    const auto st50   = vs::buildAnalysisBlendedState (baseline, baselineOuter, resA, 0.5f, sel, out50);
    const auto st100  = vs::buildAnalysisBlendedState (baseline, baselineOuter, resA, 1.0f, sel, out100);
    const auto stBack = vs::buildAnalysisBlendedState (baseline, baselineOuter, resA, 0.0f, sel, outBack0);

    CHECK (st0.children == baseline.children);
    CHECK (out0[vs::analyzerMixIndex] == Approx (0.0f));
    CHECK (stBack.children == baseline.children);
    CHECK (outBack0[vs::analyzerMixIndex] == Approx (0.0f));
    for (size_t i = 0; i < static_cast<size_t> (vs::paramCount); ++i)
    {
        if (static_cast<int> (i) == vs::analyzerMixIndex)
            continue;
        CHECK (out0[i] == Approx (baselineOuter[i]).margin (1.0e-5f));
        CHECK (outBack0[i] == Approx (baselineOuter[i]).margin (1.0e-5f));
    }
    CHECK (out100[vs::inputTrimDbIndex] == Approx (baselineOuter[vs::inputTrimDbIndex] + resA.proposedInputTrimDb).margin (0.05f));
    CHECK (out50[vs::inputTrimDbIndex] == Approx (baselineOuter[vs::inputTrimDbIndex] + 0.5f * resA.proposedInputTrimDb).margin (0.05f));
    CHECK (st100.children.size() == baseline.children.size()); // Re-analysis never duplicates child stages
}

// =================================================================================================
// 5. VS-04, VS-05, VS-11 : Primary & Creative Macros, Solo, Link & Rack Integrity
// =================================================================================================
TEST_CASE ("VS-04, VS-05, VS-11 Primary & Creative macro banks, click-free Solo, jump-free Link/Unlink, reorder and slot bounds",
           "[dsp][mrVocalStudio][vocalstudio][macros]")
{
    auto rack = createEffect (EffectType::mrVocalStudio);
    rack->prepare (48000.0, 256);

    const auto eqId      = findChildIdByType (*rack, "studioEq");
    const auto fetId     = findChildIdByType (*rack, "fetCompressor");
    const auto deEssId   = findChildIdByType (*rack, "deEsser");
    const auto satId     = findChildIdByType (*rack, "saturator");
    const auto pitchId   = findChildIdByType (*rack, "mrAutoPitch");
    const auto dblId     = findChildIdByType (*rack, "mrDoubler");
    const auto chorusId  = findChildIdByType (*rack, "chorus");
    const auto revId     = findChildIdByType (*rack, "spaceReverb");
    const auto sootherId = findChildIdByType (*rack, "mrSoother");
    REQUIRE_FALSE (eqId.empty());
    REQUIRE_FALSE (fetId.empty());
    REQUIRE_FALSE (sootherId.empty());

    // Section 4.1: Primary & Creative macros must NOT silently activate or drive mrSoother depth
    const float sootherDepthBefore = vs::effectiveChildParam (*rack, sootherId, "depth");
    for (int m = vs::macroWarmthIndex; m <= vs::macroMotionIndex; ++m)
        rack->setParam (m, 80.0f);
    CHECK (vs::effectiveChildParam (*rack, sootherId, "depth") == Approx (sootherDepthBefore));

    // Reset macros
    for (int m = vs::macroWarmthIndex; m <= vs::macroMotionIndex; ++m)
        rack->setParam (m, 0.0f);

    // Primary and Creative banks independently produce audible modulation on enabled stages
    REQUIRE (vs::setChildBypass (*rack, eqId, false));
    REQUIRE (vs::setChildBypass (*rack, fetId, false));
    REQUIRE (vs::setChildBypass (*rack, satId, false));
    if (! revId.empty())    vs::setChildBypass (*rack, revId, false);
    if (! chorusId.empty()) vs::setChildBypass (*rack, chorusId, false);
    if (! dblId.empty())    vs::setChildBypass (*rack, dblId, false);
    if (! deEssId.empty())  vs::setChildBypass (*rack, deEssId, false);
    if (! pitchId.empty())  vs::setChildBypass (*rack, pitchId, false);

    const Stereo in = makeVocalPhrase (12000, 48000.0, 220.0, 0.20, 6500.0, 0.25);
    rack->reset();
    Stereo baseOut = in;
    runBlocks (*rack, baseOut, 256);

    // Sweep Primary bank
    rack->setParam (vs::macroWarmthIndex, 70.0f);
    rack->setParam (vs::macroPresenceIndex, 60.0f);
    rack->setParam (vs::macroAirIndex, 55.0f);
    rack->setParam (vs::macroCompIndex, 75.0f);
    rack->setParam (vs::macroDeEsserIndex, 60.0f);
    rack->setParam (vs::macroDriveIndex, 65.0f);
    rack->reset();
    Stereo primaryOut = in;
    runBlocks (*rack, primaryOut, 256);
    CHECK (maxAbsDiffAligned (primaryOut, baseOut, 0, 512) > 0.01f);

    // Sweep Creative bank independently
    for (int m = vs::macroWarmthIndex; m <= vs::macroDriveIndex; ++m)
        rack->setParam (m, 0.0f);
    rack->setParam (vs::macroTuneIndex, 60.0f);
    rack->setParam (vs::macroWidthIndex, 70.0f);
    rack->setParam (vs::macroSpaceIndex, 65.0f);
    rack->setParam (vs::macroPunchIndex, 50.0f);
    rack->setParam (vs::macroMotionIndex, 60.0f);
    rack->setParam (vs::macroMixIndex, 75.0f);
    rack->reset();
    Stereo creativeOut = in;
    runBlocks (*rack, creativeOut, 256);
    CHECK (maxAbsDiffAligned (creativeOut, baseOut, 0, 512) > 0.01f);

    // VS-11 Unlink freezes audible value; Relink preserves jump-free offset
    rack->setParam (vs::macroDriveIndex, 50.0f);
    const float audibleBeforeUnlink = vs::effectiveChildParam (*rack, satId, "drive");
    REQUIRE (vs::setChildMacroLinked (*rack, satId, false));
    CHECK (vs::effectiveChildParam (*rack, satId, "drive") == Approx (audibleBeforeUnlink).margin (1.0e-3f));
    rack->setParam (vs::macroDriveIndex, 100.0f);
    CHECK (vs::effectiveChildParam (*rack, satId, "drive") == Approx (audibleBeforeUnlink).margin (1.0e-3f));
    REQUIRE (vs::setChildMacroLinked (*rack, satId, true));
    CHECK (vs::effectiveChildParam (*rack, satId, "drive") == Approx (audibleBeforeUnlink).margin (1.0e-3f));

    // VS-11 Advanced Solo isolates one child, restores prior bypasses on clear, never persists in saveState
    const auto stateBeforeSolo = rack->saveState();
    const auto rackBeforeSolo  = vs::readRackState (*rack);
    vs::setSoloChild (*rack, satId);
    CHECK (vs::soloChildId (*rack) == satId);
    CHECK (rack->saveState() == stateBeforeSolo);
    Stereo soloAudio = in;
    runBlocks (*rack, soloAudio, 256);
    REQUIRE (allFinite (soloAudio.l));
    vs::setSoloChild (*rack, "");
    CHECK (vs::soloChildId (*rack).empty());
    CHECK (vs::readRackState (*rack).children == rackBeforeSolo.children);

    // Reorder preserves stable childId & params
    const float ratioBefore = vs::getChildParam (*rack, fetId, "ratio").value_or (4.0f);
    REQUIRE (vs::moveChild (*rack, fetId, 0));
    const auto afterMove = vs::readRackState (*rack);
    CHECK (afterMove.children.front().childId == fetId);
    CHECK (vs::getChildParam (*rack, fetId, "ratio").value_or (0.0f) == Approx (ratioBefore));

    // Reject self-nesting and > 16 slots cleanly
    CHECK_FALSE (vs::isAllowedChildType ("mrVocalStudio"));
    CHECK_FALSE (vs::isAllowedChildType ("mr_vocal_studio"));
    CHECK_FALSE (vs::isAllowedChildType ("native:mr_vocal_studio"));
    std::string err;
    CHECK (vs::insertChild (*rack, "mrVocalStudio", -1, &err).empty());
    CHECK_FALSE (err.empty());

    // Fill remaining spare slots up to 16 (allowing repeated modules like second fetCompressor)
    while (static_cast<int> (vs::readRackState (*rack).children.size()) < vs::maxSlots)
    {
        const auto added = vs::insertChild (*rack, "fetCompressor", -1, &err);
        REQUIRE_FALSE (added.empty());
        CHECK (added != fetId);
    }
    CHECK (vs::readRackState (*rack).children.size() == static_cast<size_t> (vs::maxSlots));
    err.clear();
    CHECK (vs::insertChild (*rack, "optoLeveler", -1, &err).empty());
    CHECK_FALSE (err.empty());
    CHECK (vs::readRackState (*rack).children.size() == static_cast<size_t> (vs::maxSlots));
}

// =================================================================================================
// 6. VS-08, VS-09 : Full-Chain Reference Match
// =================================================================================================
TEST_CASE ("VS-08, VS-09 Full-Chain Reference Match handles identical, offset, silent/ambiguous, cancel and restore",
           "[dsp][mrVocalStudio][vocalstudio][refmatch]")
{
    const double sr = 48000.0;
    const size_t n = 96000; // 2.0 s

    auto rack = createEffect (EffectType::mrVocalStudio);
    const auto baseline = vs::readRackState (*rack);
    std::array<float, vs::paramCount> baselineOuter {};
    for (int i = 0; i < vs::paramCount; ++i)
        baselineOuter[static_cast<size_t> (i)] = rack->param (i);

    const Stereo user = makeVocalPhrase (n, sr, 220.0, 0.14);

    // Identical source & reference -> no worsening / no bogus changes
    {
        const auto rep = vs::computeReferenceMatch (
            user.l.data(), user.r.data(), static_cast<int> (n),
            user.l.data(), user.r.data(), static_cast<int> (n),
            sr, baseline, baselineOuter);
        REQUIRE (rep.valid);
        CHECK (rep.restoreState.children == baseline.children);
        CHECK (rep.restoreOuter == baselineOuter);
        for (const auto& row : rep.howClose)
        {
            CHECK (vs::matchVerdictLabel (row.verdict) != nullptr);
            CHECK (row.verdict != vs::MatchVerdict::further);
        }
    }

    // Known brighter / more compressed / echoed reference -> real rendered candidate improves distance
    {
        Stereo ref = makeVocalPhrase (n, sr, 220.0, 0.22, 6800.0, 0.08, 3500.0, 0.08);
        // Add a simple 250 ms echo on ref so delay/reverb estimators have measurable signal
        const size_t echoDelay = static_cast<size_t> (0.25 * sr);
        for (size_t i = echoDelay; i < n; ++i)
        {
            ref.l[i] += 0.22f * ref.l[i - echoDelay];
            ref.r[i] += 0.22f * ref.r[i - echoDelay];
        }
        const auto rep = vs::computeReferenceMatch (
            user.l.data(), user.r.data(), static_cast<int> (n),
            ref.l.data(), ref.r.data(), static_cast<int> (n),
            sr, baseline, baselineOuter);
        REQUIRE (rep.valid);
        REQUIRE_FALSE (rep.howClose.empty());
        bool anyImprovedOrMatched = false;
        for (const auto& row : rep.howClose)
        {
            INFO (row.dimension << ": before=" << row.beforeDistance << " after=" << row.afterDistance
                                << " verdict=" << vs::matchVerdictLabel (row.verdict));
            if (row.verdict == vs::MatchVerdict::closer || row.verdict == vs::MatchVerdict::matched)
            {
                anyImprovedOrMatched = true;
                CHECK (row.afterDistance <= row.beforeDistance + 1.0e-3f);
            }
        }
        CHECK (anyImprovedOrMatched);

        // Section 4.1: mrSoother child stays unchanged (bypassed) by default
        for (size_t i = 0; i < baseline.children.size() && i < rep.proposedState.children.size(); ++i)
            if (baseline.children[i].effectType == "mrSoother")
                CHECK (rep.proposedState.children[i].bypassed == baseline.children[i].bypassed);

        // Restore Previous matches baseline identically
        CHECK (rep.restoreState.children == baseline.children);
        CHECK (rep.restoreOuter == baselineOuter);
    }

    // Silent / ambiguous reference -> invalid or Insufficient evidence
    {
        std::vector<float> zero (n, 0.0f);
        const auto rep = vs::computeReferenceMatch (
            user.l.data(), user.r.data(), static_cast<int> (n),
            zero.data(), zero.data(), static_cast<int> (n),
            sr, baseline, baselineOuter);
        bool insufficient = ! rep.valid;
        for (const auto& row : rep.howClose)
            if (row.verdict == vs::MatchVerdict::insufficientEvidence)
                insufficient = true;
        CHECK (insufficient);
    }

    // Cancellation stops cleanly
    {
        std::atomic<bool> cancel { true };
        const auto rep = vs::computeReferenceMatch (
            user.l.data(), user.r.data(), static_cast<int> (n),
            user.l.data(), user.r.data(), static_cast<int> (n),
            sr, baseline, baselineOuter, {}, &cancel);
        CHECK (rep.cancelled);
    }
}

// =================================================================================================
// 7. VS-12 : Tracking vs Mixing Latency (Measured Impulse Agreement)
// =================================================================================================
TEST_CASE ("VS-12 Tracking vs Mixing impulse latency matches reported samples and restores full Mixing state",
           "[dsp][mrVocalStudio][vocalstudio][latency]")
{
    const double sr = 48000.0;
    auto rack = createEffect (EffectType::mrVocalStudio);
    const auto pitchId   = findChildIdByType (*rack, "mrAutoPitch");
    const auto sootherId = findChildIdByType (*rack, "mrSoother");
    const auto limId     = findChildIdByType (*rack, "limiter");
    REQUIRE_FALSE (pitchId.empty());
    REQUIRE_FALSE (sootherId.empty());

    REQUIRE (vs::setChildBypass (*rack, pitchId, false));
    REQUIRE (vs::setChildBypass (*rack, sootherId, false));
    if (! limId.empty())
        REQUIRE (vs::setChildBypass (*rack, limId, false));

    // Mixing mode
    rack->setParam (vs::trackingModeIndex, 0.0f);
    rack->prepare (sr, 256);
    Stereo warm { std::vector<float> (1024, 0.0f), std::vector<float> (1024, 0.0f) };
    runBlocks (*rack, warm, 256);
    const int mixingReported = rack->latencySamples();
    const auto telMix = vs::readTelemetry (*rack);
    CHECK_FALSE (telMix.trackingActive);
    CHECK (mixingReported >= 1024);

    // Tracking mode: low latency target (1.5..3.0 ms @ 48 kHz => 72..144 samples for tracking tuner path)
    rack->setParam (vs::trackingModeIndex, 1.0f);
    runBlocks (*rack, warm, 256);
    const int trackingReported = rack->latencySamples();
    const auto telTrack = vs::readTelemetry (*rack);
    CHECK (telTrack.trackingActive);
    CHECK (telTrack.trackingSubstitutionsMask != 0u);
    CHECK (trackingReported < mixingReported);
    CHECK (trackingReported <= 144); // <= 3.0 ms @ 48 kHz

    // Measure impulse latency on linear/unity path (bypass pitch correction retune amount = 0 so impulse stays sharp)
    REQUIRE (vs::setChildBypass (*rack, pitchId, true));
    REQUIRE (vs::setChildParam (*rack, sootherId, "depth", 0.0f));
    if (! limId.empty())
        REQUIRE (vs::setChildBypass (*rack, limId, true));

    // Mixing impulse measurement (with Soother enabled at depth=0)
    rack->setParam (vs::trackingModeIndex, 0.0f);
    runBlocks (*rack, warm, 256);
    const int mixImpReported = rack->latencySamples();
    const int mixImpMeasured = measureImpulseLatency (*rack, sr, 256);
    INFO ("Mixing impulse: reported=" << mixImpReported << " measured=" << mixImpMeasured);
    CHECK (mixImpMeasured == mixImpReported);

    // Tracking impulse measurement
    rack->setParam (vs::trackingModeIndex, 1.0f);
    runBlocks (*rack, warm, 256);
    const int trkImpReported = rack->latencySamples();
    const int trkImpMeasured = measureImpulseLatency (*rack, sr, 256);
    INFO ("Tracking impulse: reported=" << trkImpReported << " measured=" << trkImpMeasured);
    CHECK (trkImpMeasured == trkImpReported);

    // Exit Tracking -> restores full Mixing latency
    rack->setParam (vs::trackingModeIndex, 0.0f);
    runBlocks (*rack, warm, 256);
    CHECK (rack->latencySamples() == mixImpReported);
}

// =================================================================================================
// 8. VS-13 : Smart Key Finder & Song Info Isolation
// =================================================================================================
TEST_CASE ("VS-13 Smart Key Finder ranks C major & A minor accurately, flags percussion/silence, preserves manual override",
           "[dsp][mrVocalStudio][vocalstudio][keyfinder]")
{
    const double sr = 48000.0;
    const size_t n = 96000;

    // C major: C - F - G - C
    {
        const Stereo cMaj = makeChordProgression (n, sr, { { 60, 64, 67 }, { 65, 69, 72 }, { 67, 71, 74 }, { 60, 64, 67 } });
        const auto res = vs::detectAudioKey (cMaj.l.data(), cMaj.r.data(), static_cast<int> (n), sr);
        INFO ("C major keyfinder: valid=" << res.valid << " percussive=" << res.percussiveOrNoise
                                          << " ambiguous=" << res.ambiguous << " notice=" << res.notice);
        REQUIRE (res.valid);
        REQUIRE_FALSE (res.candidates.empty());
        CHECK (res.candidates.front().tonic == 0);      // C
        CHECK (res.candidates.front().scaleIndex == 1); // Major
        bool hasRelativeMinor = false;
        for (const auto& c : res.candidates)
            if (c.tonic == 9 && c.scaleIndex == 2)
                hasRelativeMinor = true;
        CHECK (hasRelativeMinor);
    }

    // A minor: Am - Dm - E - Am
    {
        const Stereo aMin = makeChordProgression (n, sr, { { 57, 60, 64 }, { 62, 65, 69 }, { 64, 68, 71 }, { 57, 60, 64 } });
        const auto res = vs::detectAudioKey (aMin.l.data(), aMin.r.data(), static_cast<int> (n), sr);
        REQUIRE (res.valid);
        REQUIRE_FALSE (res.candidates.empty());
        CHECK (res.candidates.front().tonic == 9);      // A
        CHECK (res.candidates.front().scaleIndex == 2); // Minor
    }

    // Silence flagged
    {
        std::vector<float> zero (n, 0.0f);
        const auto res = vs::detectAudioKey (zero.data(), zero.data(), static_cast<int> (n), sr);
        CHECK (res.silent);
        CHECK_FALSE (res.valid);
    }

    // Percussive / white noise flagged ambiguous or percussive
    {
        Lcg rng (0xBEEFu);
        std::vector<float> noise (n);
        for (size_t i = 0; i < n; ++i)
        {
            const bool hit = (i % 12000) < 400;
            noise[i] = hit ? static_cast<float> (0.5 * rng.next()) : 0.0f;
        }
        const auto res = vs::detectAudioKey (noise.data(), noise.data(), static_cast<int> (n), sr);
        CHECK ((res.percussiveOrNoise || res.ambiguous || ! res.valid));
    }

    // Manual key override preserved when followSongKey == 0
    {
        auto rack = createEffect (EffectType::mrVocalStudio);
        rack->setParam (vs::followSongKeyIndex, 0.0f);
        rack->setParam (vs::manualKeyIndex, 2.0f);   // D
        rack->setParam (vs::manualScaleIndex, 2.0f); // Minor
        vs::applyLinkedSongKey (*rack, true, 0, 1, 0x0AB5u); // Song Info C major
        CHECK (rack->param (vs::manualKeyIndex) == Approx (2.0f));
        CHECK (rack->param (vs::manualScaleIndex) == Approx (2.0f));
    }
}

// =================================================================================================
// 9. VS-15, VS-16, VS-17, VS-18, VS-20 : Moments, Stabilizer, Breath, Custom Flow & Exchange
// =================================================================================================
TEST_CASE ("VS-15 All 12 Vocal Moments render cleanly with pre-roll, tails, fades, clamping and dry bypass",
           "[dsp][mrVocalStudio][vocalstudio][moments]")
{
    const auto& moments = vs::allMoments();
    REQUIRE (moments.size() == 12);
    std::set<std::string> ids, names;
    for (const auto& m : moments)
    {
        CHECK (isPureAscii (m.id));
        CHECK (isPureAscii (m.name));
        CHECK (isPureAscii (m.description));
        CHECK (ids.insert (m.id).second);
        CHECK (names.insert (m.name).second);
    }

    const double sr = 48000.0;
    const Stereo phrase = makeVocalPhrase (96000, sr, 240.0, 0.22);

    for (const auto& m : moments)
    {
        INFO ("Moment: " << m.name);
        vs::MomentSpec spec;
        spec.kind = m.kind;
        spec.startSample = 24000;
        spec.endSample = 48000;
        spec.wetMix = 0.75f;
        spec.fadeMs = m.defaultFadeMs;
        spec.preRollSec = m.defaultPreRollSec;
        spec.tailSec = m.defaultTailSec;

        const auto res = vs::renderVocalMoment (phrase.l.data(), phrase.r.data(),
                                                static_cast<int> (phrase.size()), sr, 120.0, spec);
        REQUIRE (res.ok);
        REQUIRE (res.left.size() == res.right.size());
        REQUIRE_FALSE (res.left.empty());
        CHECK (allFinite (res.left));
        CHECK (allFinite (res.right));
        CHECK (res.actualEndSample >= spec.endSample);
        if (m.kind == vs::MomentKind::reverseEntrance)
            CHECK (res.actualStartSample < spec.startSample);

        // Bypassed moment leaves audio unchanged
        spec.bypassed = true;
        const auto byp = vs::renderVocalMoment (phrase.l.data(), phrase.r.data(),
                                                static_cast<int> (phrase.size()), sr, 120.0, spec);
        REQUIRE (byp.ok);
        float maxDiff = 0.0f;
        for (size_t i = 0; i < byp.left.size() && static_cast<size_t> (byp.actualStartSample) + i < phrase.size(); ++i)
            maxDiff = std::max (maxDiff, std::fabs (byp.left[i] - phrase.l[static_cast<size_t> (byp.actualStartSample) + i]));
        CHECK (maxDiff < 1.0e-5f);
    }

    // Reverse Entrance at sample 0 clamps actualStartSample cleanly to 0
    vs::MomentSpec atStart;
    atStart.kind = vs::MomentKind::reverseEntrance;
    atStart.startSample = 0;
    atStart.endSample = 16000;
    atStart.preRollSec = 0.8f;
    const auto clamped = vs::renderVocalMoment (phrase.l.data(), phrase.r.data(),
                                                static_cast<int> (phrase.size()), sr, 120.0, atStart);
    REQUIRE (clamped.ok);
    CHECK (clamped.actualStartSample == 0);
    CHECK (allFinite (clamped.left));
}

TEST_CASE ("VS-16 Vocal Stabilizer smooths broad tonal tilt distinctly from Rider & Soother",
           "[dsp][mrVocalStudio][vocalstudio][stabilizer]")
{
    const double sr = 48000.0;
    auto rack = createEffect (EffectType::mrVocalStudio);
    rack->prepare (sr, 256);

    // Bright vs dark signals
    Stereo bright { std::vector<float> (24000), std::vector<float> (24000) };
    Stereo dark   { std::vector<float> (24000), std::vector<float> (24000) };
    for (size_t i = 0; i < 24000; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const float hi = 0.25f * static_cast<float> (std::sin (2.0 * kPi * 6000.0 * t));
        const float lo = 0.25f * static_cast<float> (std::sin (2.0 * kPi * 180.0 * t));
        bright.l[i] = bright.r[i] = hi + 0.02f * lo;
        dark.l[i]   = dark.r[i]   = lo + 0.02f * hi;
    }

    // At strength 0 -> transparent
    rack->setParam (vs::stabilizerStrengthIndex, 0.0f);
    Stereo bOff = bright;
    runBlocks (*rack, bOff, 256);
    CHECK (maxAbsDiffAligned (bOff, bright, rack->latencySamples(), 256) < kNull100);
    CHECK (std::fabs (vs::readTelemetry (*rack).stabilizerTiltDb) < 1.0e-3f);

    // At strength 85% -> negative tilt on bright, positive tilt on dark
    rack->setParam (vs::stabilizerStrengthIndex, 85.0f);
    rack->setParam (vs::stabilizerSpeedIndex, 80.0f);
    rack->reset();
    Stereo bOn = bright;
    runBlocks (*rack, bOn, 256);
    const float brightTilt = vs::readTelemetry (*rack).stabilizerTiltDb;

    rack->reset();
    Stereo dOn = dark;
    runBlocks (*rack, dOn, 256);
    const float darkTilt = vs::readTelemetry (*rack).stabilizerTiltDb;

    INFO ("brightTilt=" << brightTilt << " dB, darkTilt=" << darkTilt << " dB");
    CHECK (brightTilt < 0.0f);
    CHECK (darkTilt > 0.0f);
}

TEST_CASE ("VS-17 Adaptive Breath Control attenuates breath bursts while protecting voiced vowels",
           "[dsp][mrVocalStudio][vocalstudio][breath]")
{
    const double sr = 48000.0;
    const size_t n = 48000; // 1.0 s: [0.0..0.4s] breath noise, [0.45..0.95s] strong voiced vowel
    Stereo src { std::vector<float> (n, 0.0f), std::vector<float> (n, 0.0f) };
    Lcg rng (0xB4EA7u);
    for (size_t i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        if (t >= 0.02 && t <= 0.40)
        {
            const float b = 0.035f * static_cast<float> (rng.next());
            src.l[i] = src.r[i] = b;
        }
        else if (t >= 0.45 && t <= 0.95)
        {
            const float v = 0.25f * static_cast<float> (std::sin (2.0 * kPi * 220.0 * t)
                                                      + 0.4 * std::sin (2.0 * kPi * 440.0 * t));
            src.l[i] = src.r[i] = v;
        }
    }

    auto rack = createEffect (EffectType::mrVocalStudio);
    rack->prepare (sr, 256);
    rack->setParam (vs::breathAttenDbIndex, 14.0f);
    rack->setParam (vs::breathSensIndex, 80.0f);

    Stereo out = src;
    runBlocks (*rack, out, 256);
    REQUIRE (allFinite (out.l));

    const float breathInRms  = rmsRange (src.l, static_cast<size_t> (0.10 * sr), static_cast<size_t> (0.35 * sr));
    const float breathOutRms = rmsRange (out.l, static_cast<size_t> (0.10 * sr), static_cast<size_t> (0.35 * sr));
    const float vowelInRms   = rmsRange (src.l, static_cast<size_t> (0.55 * sr), static_cast<size_t> (0.90 * sr));
    const float vowelOutRms  = rmsRange (out.l, static_cast<size_t> (0.55 * sr), static_cast<size_t> (0.90 * sr));

    INFO ("breath ratio=" << (breathOutRms / breathInRms) << " vowel ratio=" << (vowelOutRms / vowelInRms));
    CHECK (breathOutRms < breathInRms * 0.70f);
    CHECK (vowelOutRms > vowelInRms * 0.85f);
}

TEST_CASE ("VS-18 Custom Assistant Flow validates, serializes and executes deterministically offline",
           "[dsp][mrVocalStudio][vocalstudio][flow]")
{
    auto flow = vs::defaultCustomFlow();
    std::string err;
    REQUIRE (vs::validateCustomFlow (flow, &err));
    const auto encoded = vs::encodeCustomFlow (flow);
    CHECK (isPureAscii (encoded));
    vs::CustomFlow decoded;
    REQUIRE (vs::decodeCustomFlow (encoded, decoded));
    CHECK (decoded.steps.size() == flow.steps.size());

    // Skip cleanup and reorder color before dynamics
    for (auto& s : flow.steps)
        if (s.kind == vs::FlowStepKind::cleanup)
            s.enabled = false;
    REQUIRE (vs::validateCustomFlow (flow, &err));

    const Stereo take = makeVocalPhrase (48000, 48000.0, 220.0, 0.14, 6500.0, 0.25);
    auto rack = createEffect (EffectType::mrVocalStudio);
    const auto baseState = vs::readRackState (*rack);
    std::array<float, vs::paramCount> baseOuter {};
    for (int i = 0; i < vs::paramCount; ++i)
        baseOuter[static_cast<size_t> (i)] = rack->param (i);

    const auto r1 = vs::executeCustomFlow (flow, take.l.data(), take.r.data(), static_cast<int> (take.size()),
                                           48000.0, baseState, baseOuter);
    const auto r2 = vs::executeCustomFlow (flow, take.l.data(), take.r.data(), static_cast<int> (take.size()),
                                           48000.0, baseState, baseOuter);
    REQUIRE (r1.ok);
    REQUIRE (r2.ok);
    CHECK (r1.executedSteps == r2.executedSteps);
    CHECK (r1.resultingOuter == r2.resultingOuter);
    CHECK (r1.resultingState.children == r2.resultingState.children);
}

TEST_CASE ("VS-20 Singer Profiles, Portable Exchange JSON round-trip and hostile payload + 320 fuzz rejection",
           "[dsp][mrVocalStudio][vocalstudio][exchange]")
{
    auto rack = createEffect (EffectType::mrVocalStudio);
    const auto fetId = findChildIdByType (*rack, "fetCompressor");
    REQUIRE_FALSE (fetId.empty());
    REQUIRE (vs::setChildBypass (*rack, fetId, false));
    const std::string blob = rack->saveState();
    REQUIRE (isPureAscii (blob));
    REQUIRE (blob.size() <= static_cast<size_t> (vs::maxStateBytes));

    // Singer Profile round-trip
    {
        vs::SingerProfile sp;
        sp.name = "Warm Baritone";
        sp.preferredRegister = 1;
        sp.targetActiveRmsDb = -17.5f;
        sp.protectTuning = true;
        sp.rackStateBlob = blob;
        const auto json = vs::exportSingerProfileJson (sp);
        CHECK (isPureAsciiMultiline (json));
        vs::SingerProfile back;
        std::string err;
        REQUIRE (vs::importSingerProfileJson (json, back, &err));
        CHECK (back.name == sp.name);
        CHECK (back.preferredRegister == 1);
        CHECK (back.targetActiveRmsDb == Approx (-17.5f));
        CHECK (back.protectTuning);
        CHECK (back.rackStateBlob == blob);
    }

    // Portable Preset Package round-trip
    {
        vs::PortablePresetPackage pkg;
        pkg.id = "userWarmRoom01";
        pkg.name = "Warm Room Lead";
        pkg.role = "Lead Vocal";
        pkg.collection = "Small Room";
        pkg.author = "Studio Engineer";
        pkg.description = "Close room vocal with gentle FET control.";
        pkg.outerParams[vs::macroWarmthIndex] = 32.0f;
        pkg.outerParams[vs::macroMixIndex] = 100.0f;
        pkg.rackStateBlob = blob;
        const auto json = vs::exportPortablePresetJson (pkg);
        CHECK (isPureAsciiMultiline (json));
        vs::PortablePresetPackage back;
        std::string err;
        REQUIRE (vs::importPortablePresetJson (json, back, &err));
        CHECK (back.id == pkg.id);
        CHECK (back.name == pkg.name);
        CHECK (back.collection == pkg.collection);
        CHECK (back.outerParams[vs::macroWarmthIndex] == Approx (32.0f));
        CHECK (back.rackStateBlob == blob);
    }

    // Hostile payload rejections
    const std::vector<std::string> hostile {
        R"json({"schemaVersion":1,"id":"x","name":"../../etc/passwd","rackStateBlob":""})json",
        R"json({"schemaVersion":1,"id":"x","name":"C:\\Windows\\System32\\cmd.exe","rackStateBlob":""})json",
        R"json({"schemaVersion":1,"id":"x","name":"<script>alert(1)</script>","rackStateBlob":""})json",
        R"json({"schemaVersion":1,"id":"x","name":"http://evil.example/payload","rackStateBlob":""})json",
        R"json({"schemaVersion":1,"id":"x","description":"powershell -enc AAAA","rackStateBlob":""})json",
        R"json({"schemaVersion":1,"id":"x","description":"eval(bad)","rackStateBlob":""})json",
        "{ malformed json",
        "",
        std::string (70000, 'A'),
    };
    for (const auto& bad : hostile)
    {
        vs::PortablePresetPackage out;
        std::string err;
        CHECK_FALSE (vs::importPortablePresetJson (bad, out, &err));
    }

    // Oversized rackStateBlob rejected
    {
        vs::RackState out;
        std::string err;
        CHECK_FALSE (vs::decodeState (std::string (vs::maxStateBytes + 256, 'x'), out, &err));
    }

    // 320 deterministic fuzzed state payloads never crash or corrupt live audio
    {
        Lcg rng (0xF0221234u);
        const std::string validBefore = rack->saveState();
        for (int iter = 0; iter < 320; ++iter)
        {
            const size_t sz = static_cast<size_t> (rng.nextU32() % 512u);
            std::string fuzzed;
            fuzzed.reserve (sz);
            for (size_t j = 0; j < sz; ++j)
                fuzzed.push_back (static_cast<char> (rng.nextU32() & 0xFFu));
            vs::RackState tmp;
            (void) vs::decodeState (fuzzed, tmp);
            vs::PortablePresetPackage pkg;
            (void) vs::importPortablePresetJson (fuzzed, pkg);
            rack->loadState (fuzzed);
        }
        CHECK (rack->saveState() == validBefore);
        rack->prepare (48000.0, 256);
        Stereo io = makeVocalPhrase (1024, 48000.0, 220.0, 0.15);
        runBlocks (*rack, io, 256);
        CHECK (allFinite (io.l));
        CHECK (allFinite (io.r));
    }
}

// =================================================================================================
// 10. All 111 Factory Presets (Init + V01..V98 + I01..I12)
// =================================================================================================
TEST_CASE ("All 111 Mr. Vocal Studio factory presets load from randomized state, produce finite audio, are unique and instrument-safe",
           "[dsp][mrVocalStudio][vocalstudio][presets]")
{
    const auto& bank = builtInPresets (EffectType::mrVocalStudio);
    const auto& specs = paramSpecs (EffectType::mrVocalStudio);
    REQUIRE (bank.size() == 111);
    REQUIRE (specs.size() == 30);

    std::set<std::string> ids, names;
    std::set<std::vector<int>> distinctParamVectors;
    int vocalCount = 0;
    int instCount = 0;
    bool sawInit = false;

    auto fx = createEffect (EffectType::mrVocalStudio);
    fx->prepare (48000.0, 256);
    Lcg rng (0x111FAC7u);
    const Stereo probe = makeVocalPhrase (2048, 48000.0, 220.0, 0.18);

    for (const auto& p : bank)
    {
        INFO ("Preset: " << p.id << " / " << p.name);
        REQUIRE (isPureAscii (p.id));
        REQUIRE (isPureAscii (p.name));
        REQUIRE (isPureAscii (p.group));
        REQUIRE (isPureAscii (p.description));
        REQUIRE (ids.insert (p.id).second);
        REQUIRE (names.insert (p.name).second);

        if (p.id == "mrVocalStudioInit")
            sawInit = true;
        else if (p.id.rfind ("mrVocalStudioV", 0) == 0)
            ++vocalCount;
        else if (p.id.rfind ("mrVocalStudioI", 0) == 0)
            ++instCount;

        // Randomize prior state before loading preset
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const float u = static_cast<float> (0.5 * (rng.next() + 1.0));
            fx->setParam (static_cast<int> (i), specs[i].min + u * (specs[i].max - specs[i].min));
        }

        const auto vals = valuesFor (EffectType::mrVocalStudio, p);
        REQUIRE (vals.size() == 30);
        std::vector<int> q;
        q.reserve (vals.size());
        for (size_t i = 0; i < vals.size(); ++i)
        {
            REQUIRE (std::isfinite (vals[i]));
            REQUIRE (vals[i] >= specs[i].min);
            REQUIRE (vals[i] <= specs[i].max);
            fx->setParam (static_cast<int> (i), vals[i]);
            q.push_back (static_cast<int> (std::lround (vals[i] * 1000.0f)));
        }
        CHECK (distinctParamVectors.insert (q).second);

        // Instrument safety: all 12 I01..I12 presets keep Tune off!
        if (p.id.rfind ("mrVocalStudioI", 0) == 0)
        {
            CHECK (vals[static_cast<size_t> (vs::macroTuneIndex)] == Approx (0.0f));
            CHECK (vals[static_cast<size_t> (vs::breathAttenDbIndex)] == Approx (0.0f));
        }

        fx->reset();
        Stereo io = probe;
        runBlocks (*fx, io, 256);
        REQUIRE (allFinite (io.l));
        REQUIRE (allFinite (io.r));
        CHECK (peakAbs (io.l) < 16.0f);
    }

    CHECK (sawInit);
    CHECK (vocalCount == 98);
    CHECK (instCount == 12);
    CHECK (distinctParamVectors.size() == 111);
}

// =================================================================================================
// 11. Hidden Performance Benchmark ([.perf][vocalstudio-perf])
// =================================================================================================
TEST_CASE ("Mr. Vocal Studio performance benchmark (1 and 8 racks, Mixing and Tracking at 48 kHz / 128 samples)",
           "[.perf][vocalstudio-perf]")
{
    const double sr = 48000.0;
    const int block = 128;
    const int blocks = 1500; // 4.0 seconds of audio
    const double deadlineMs = 1000.0 * static_cast<double> (block) / sr; // 2.6667 ms

    auto bench = [&] (const char* label, int rackCount, bool tracking)
    {
        std::vector<std::unique_ptr<Effect>> racks;
        racks.reserve (static_cast<size_t> (rackCount));
        for (int r = 0; r < rackCount; ++r)
        {
            auto fx = createEffect (EffectType::mrVocalStudio);
            fx->prepare (sr, block);
            for (const char* t : { "mrAutoPitch", "gate", "studioEq", "mrSoother", "fetCompressor", "deEsser", "saturator", "spaceReverb" })
            {
                const auto cid = findChildIdByType (*fx, t);
                if (! cid.empty())
                    vs::setChildBypass (*fx, cid, false);
            }
            fx->setParam (vs::trackingModeIndex, tracking ? 1.0f : 0.0f);
            fx->setParam (vs::macroWarmthIndex, 35.0f);
            fx->setParam (vs::macroCompIndex, 45.0f);
            fx->setParam (vs::macroDeEsserIndex, 30.0f);
            fx->setParam (vs::macroSpaceIndex, 25.0f);
            racks.push_back (std::move (fx));
        }

        const Stereo src = makeVocalPhrase (static_cast<size_t> (block), sr, 240.0, 0.20);
        // Warmup
        for (int w = 0; w < 64; ++w)
        {
            for (auto& fx : racks)
            {
                Stereo io = src;
                fx->process (io.l.data(), io.r.data(), block, nullptr, nullptr, 120.0);
            }
        }

        double totalMs = 0.0;
        double worstBlockMs = 0.0;
        int overruns = 0;
        for (int b = 0; b < blocks; ++b)
        {
            const auto t0 = std::chrono::steady_clock::now();
            for (auto& fx : racks)
            {
                Stereo io = src;
                fx->process (io.l.data(), io.r.data(), block, nullptr, nullptr, 120.0);
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double ms = std::chrono::duration<double, std::milli> (t1 - t0).count();
            totalMs += ms;
            worstBlockMs = std::max (worstBlockMs, ms);
            if (ms > deadlineMs)
                ++overruns;
        }
        const double avgBlockMs = totalMs / static_cast<double> (blocks);
        const double cpuPct = 100.0 * (avgBlockMs / deadlineMs);
        std::printf ("[vocalstudio-perf] %-22s racks=%d mode=%-8s avg=%.4fms worst=%.4fms cpu=%.2f%% overruns=%d/%d (deadline=%.3fms)\n",
                     label, rackCount, tracking ? "Tracking" : "Mixing", avgBlockMs, worstBlockMs, cpuPct, overruns, blocks, deadlineMs);
        CHECK (avgBlockMs < deadlineMs);
    };

    bench ("1-rack Mixing",   1, false);
    bench ("8-rack Mixing",   8, false);
    bench ("1-rack Tracking", 1, true);
    bench ("8-rack Tracking", 8, true);
}
