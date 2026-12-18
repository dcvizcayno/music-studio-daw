#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrDenoise.h>
#include <ms/dsp/MrSoother.h>
#include <ms/dsp/StudioEq.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;
namespace soo = ms::dsp::mrSoother;

// Mr. Soother test suite (brief section 9, gates T01 .. T08 and T10). Everything is measured on the real effect,
// through the public Effect API, with fixed seeds and independent reference calculations (sine projections,
// RBJ band-pass energies, impulse responses). The signal levels are chosen so that the thresholds in the
// brief (for example "at least 3 dB local attenuation" or "below -100 dBFS") are measured, not assumed.

namespace
{
    constexpr double kPi = std::numbers::pi;
    constexpr float kNull100 = 1.0e-5f;     // -100 dBFS
    constexpr float kNull90  = 3.2e-5f;     // -90 dBFS

    using FxPtr = std::unique_ptr<Effect>;
    using Cd = std::complex<double>;

    struct Stereo
    {
        std::vector<float> l, r;
        [[nodiscard]] size_t size() const { return l.size(); }
    };

    // ---------------------------------------------------------------------------------------------
    // Settings
    // ---------------------------------------------------------------------------------------------
    /** A neutral, fully specified setting. Every band is disabled so the sensitivity is flat. */
    struct Cfg
    {
        float mode = 0.0f, depth = 70.0f, detail = 80.0f, attackMs = 9.0f, releaseMs = 105.0f;
        float tiltDetailLo = 0.0f, tiltDetailHi = 0.0f, tiltAttackLo = 0.0f, tiltAttackHi = 0.0f, tiltReleaseLo = 0.0f, tiltReleaseHi = 0.0f;
        float lowHz = 20.0f, highHz = 20000.0f;
        float stereoMode = 0.0f, link = 100.0f, focus = 0.0f, keyMode = 0.0f, maxCutDb = 6.0f;
        float wetTrimDb = 0.0f, mix = 100.0f, outDb = 0.0f;
        float quality = 0.0f, phase = 0.0f, lowLatency = 0.0f;
    };

    void apply (Effect& fx, const Cfg& c)
    {
        fx.setParam (soo::modeIndex, c.mode);
        fx.setParam (soo::depthIndex, c.depth);
        fx.setParam (soo::detailIndex, c.detail);
        fx.setParam (soo::attackMsIndex, c.attackMs);
        fx.setParam (soo::releaseMsIndex, c.releaseMs);
        fx.setParam (soo::tiltDetailLoIndex, c.tiltDetailLo);
        fx.setParam (soo::tiltDetailHiIndex, c.tiltDetailHi);
        fx.setParam (soo::tiltAttackLoIndex, c.tiltAttackLo);
        fx.setParam (soo::tiltAttackHiIndex, c.tiltAttackHi);
        fx.setParam (soo::tiltReleaseLoIndex, c.tiltReleaseLo);
        fx.setParam (soo::tiltReleaseHiIndex, c.tiltReleaseHi);
        fx.setParam (soo::lowHzIndex, c.lowHz);
        fx.setParam (soo::highHzIndex, c.highHz);
        fx.setParam (soo::stereoModeIndex, c.stereoMode);
        fx.setParam (soo::linkIndex, c.link);
        fx.setParam (soo::focusIndex, c.focus);
        fx.setParam (soo::keyModeIndex, c.keyMode);
        fx.setParam (soo::maxCutDbIndex, c.maxCutDb);
        fx.setParam (soo::wetTrimDbIndex, c.wetTrimDb);
        fx.setParam (soo::mixIndex, c.mix);
        fx.setParam (soo::outDbIndex, c.outDb);
        fx.setParam (soo::qualityIndex, c.quality);
        fx.setParam (soo::phaseIndex, c.phase);
        fx.setParam (soo::lowLatencyIndex, c.lowLatency);
        for (int b = 0; b < soo::bandCount; ++b)
        {
            fx.setParam (soo::bandParam (b, soo::bEnabled), 0.0f);
            fx.setParam (soo::bandParam (b, soo::bShape), 0.0f);
            fx.setParam (soo::bandParam (b, soo::bFreq), 1000.0f);
            fx.setParam (soo::bandParam (b, soo::bSens), 0.0f);
            fx.setParam (soo::bandParam (b, soo::bQ), 1.0f);
            fx.setParam (soo::bandParam (b, soo::bSlope), 12.0f);
            fx.setParam (soo::bandParam (b, soo::bFocus), 0.0f);
        }
    }

    void setBand (Effect& fx, int band, soo::Shape shape, float freq, float sensDb, float q = 1.0f, float slope = 12.0f, float focus = 0.0f)
    {
        fx.setParam (soo::bandParam (band, soo::bEnabled), 1.0f);
        fx.setParam (soo::bandParam (band, soo::bShape), static_cast<float> (static_cast<int> (shape)));
        fx.setParam (soo::bandParam (band, soo::bFreq), freq);
        fx.setParam (soo::bandParam (band, soo::bSens), sensDb);
        fx.setParam (soo::bandParam (band, soo::bQ), q);
        fx.setParam (soo::bandParam (band, soo::bSlope), slope);
        fx.setParam (soo::bandParam (band, soo::bFocus), focus);
    }

    void loadPreset (Effect& fx, const std::string& code)
    {
        EffectType type = EffectType::eq;
        const auto* p = findBuiltInPreset ("mrSoother" + code, &type);
        REQUIRE (p != nullptr);
        REQUIRE (type == EffectType::mrSoother);
        const auto values = valuesFor (EffectType::mrSoother, *p);
        REQUIRE (values.size() == static_cast<size_t> (soo::paramCount));
        for (size_t i = 0; i < values.size(); ++i)
            fx.setParam (static_cast<int> (i), values[i]);
    }

    /** Processes silence so the configuration is committed (the reported latency becomes the active one), then clears history. */
    void commit (Effect& fx, int block = 512)
    {
        std::vector<float> a (static_cast<size_t> (block), 0.0f), b (static_cast<size_t> (block), 0.0f);
        for (int i = 0; i < 2; ++i)
            fx.process (a.data(), b.data(), block, nullptr, nullptr, 120.0);
        fx.reset();
    }

    FxPtr makeFx (double sr = 48000.0, int block = 512)
    {
        auto fx = createEffect (EffectType::mrSoother);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, block);
        return fx;
    }

    FxPtr makeFx (const Cfg& c, double sr = 48000.0, int block = 512)
    {
        auto fx = makeFx (sr, block);
        apply (*fx, c);
        commit (*fx, block);
        return fx;
    }

    // ---------------------------------------------------------------------------------------------
    // Signals
    // ---------------------------------------------------------------------------------------------
    struct Lcg
    {
        std::uint32_t s;
        explicit Lcg (std::uint32_t seed) : s (seed) {}
        double next()   // uniform in [-1, 1)
        {
            s = s * 1664525u + 1013904223u;
            return static_cast<double> (s >> 8) / 8388608.0 - 1.0;
        }
    };

    std::vector<float> sineVec (size_t n, double f, double amp, double sr, double phase = 0.0)
    {
        std::vector<float> v (n);
        for (size_t i = 0; i < n; ++i)
            v[i] = static_cast<float> (amp * std::sin (2.0 * kPi * f * static_cast<double> (i) / sr + phase));
        return v;
    }

    std::vector<float> whiteNoise (size_t n, std::uint32_t seed, double amp)
    {
        Lcg g (seed);
        std::vector<float> v (n);
        for (auto& x : v)
            x = static_cast<float> (amp * g.next());
        return v;
    }

    /** Pink noise (equal power per octave, Kellet filter) scaled to an exact RMS. */
    std::vector<float> pinkNoise (size_t n, std::uint32_t seed, double rmsTarget)
    {
        Lcg g (seed);
        double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
        std::vector<double> d (n);
        for (size_t i = 0; i < n + 2000; ++i)
        {
            const double w = g.next();
            b0 = 0.99886 * b0 + w * 0.0555179;
            b1 = 0.99332 * b1 + w * 0.0750759;
            b2 = 0.96900 * b2 + w * 0.1538520;
            b3 = 0.86650 * b3 + w * 0.3104856;
            b4 = 0.55000 * b4 + w * 0.5329522;
            b5 = -0.7616 * b5 - w * 0.0168980;
            const double p = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362;
            b6 = w * 0.115926;
            if (i >= 2000)
                d[i - 2000] = p;
        }
        double acc = 0.0;
        for (const double x : d)
            acc += x * x;
        const double scale = rmsTarget / std::sqrt (std::max (1.0e-30, acc / static_cast<double> (std::max<size_t> (1, n))));
        std::vector<float> v (n);
        for (size_t i = 0; i < n; ++i)
            v[i] = static_cast<float> (d[i] * scale);
        return v;
    }

    void addInto (std::vector<float>& dst, const std::vector<float>& src, size_t from = 0)
    {
        for (size_t i = 0; i < src.size() && from + i < dst.size(); ++i)
            dst[from + i] += src[i];
    }

    Stereo dualMono (const std::vector<float>& v) { return { v, v }; }

    /** Amplitude of a sine that sits `dbAbove` dB above a pink bed of the given RMS, comparing the tone with the bed's
        power in one third of an octave around it (the bed spans about ten octaves). */
    double toneAmpAbovePink (double bedRms, double dbAbove)
    {
        return bedRms * std::sqrt (2.0 * std::pow (10.0, dbAbove / 10.0) / 30.0);
    }

    // ---------------------------------------------------------------------------------------------
    // Running and measuring
    // ---------------------------------------------------------------------------------------------
    void run (Effect& fx, Stereo& io, int block = 512, const Stereo* key = nullptr)
    {
        const int n = static_cast<int> (io.size());
        for (int pos = 0; pos < n; pos += block)
        {
            const int len = std::min (block, n - pos);
            const auto p = static_cast<size_t> (pos);
            fx.process (io.l.data() + pos, io.r.data() + pos, len,
                        key != nullptr ? key->l.data() + p : nullptr, key != nullptr ? key->r.data() + p : nullptr, 120.0);
        }
    }

    Stereo processed (Effect& fx, const Stereo& in, int block = 512, const Stereo* key = nullptr)
    {
        Stereo out = in;
        run (fx, out, block, key);
        return out;
    }

    bool allFinite (const std::vector<float>& v)
    {
        for (const float x : v)
            if (! std::isfinite (x))
                return false;
        return true;
    }

    float peakOf (const std::vector<float>& v, size_t from = 0, size_t to = std::numeric_limits<size_t>::max())
    {
        float p = 0.0f;
        for (size_t i = from; i < std::min (to, v.size()); ++i)
            p = std::max (p, std::fabs (v[i]));
        return p;
    }

    double rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        to = std::min (to, v.size());
        if (to <= from)
            return 0.0;
        double acc = 0.0;
        for (size_t i = from; i < to; ++i)
            acc += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return std::sqrt (acc / static_cast<double> (to - from));
    }

    double toDb (double linear) { return 20.0 * std::log10 (std::max (1.0e-12, linear)); }

    /** Largest |out[i + shift] - ref[i]| for i in [from, to): `out` is the delayed one. */
    float maxDiff (const std::vector<float>& out, const std::vector<float>& ref, size_t shift, size_t from, size_t to)
    {
        float m = 0.0f;
        for (size_t i = from; i < to && i + shift < out.size() && i < ref.size(); ++i)
            m = std::max (m, std::fabs (out[i + shift] - ref[i]));
        return m;
    }

    Cd project (const std::vector<float>& x, double f, double sr, size_t begin, size_t count)
    {
        double re = 0.0, im = 0.0;
        for (size_t i = begin; i < begin + count && i < x.size(); ++i)
        {
            const double ph = 2.0 * kPi * f * static_cast<double> (i) / sr;
            re += static_cast<double> (x[i]) * std::cos (ph);
            im -= static_cast<double> (x[i]) * std::sin (ph);
        }
        return { re, im };
    }

    /** A whole number of cycles of f that lasts about `seconds` (at least eight cycles). */
    size_t cycleWindow (double f, double sr, double seconds)
    {
        const double cycles = std::max (8.0, std::floor (seconds * f));
        return static_cast<size_t> (std::llround (cycles * sr / f));
    }

    /** Gain in dB of the component at f between `in` (read from `begin`) and `out` (read `shift` samples later). */
    double gainAt (const std::vector<float>& in, const std::vector<float>& out, double f, double sr, size_t shift, size_t begin, double seconds)
    {
        const size_t count = cycleWindow (f, sr, seconds);
        const double a = std::abs (project (in, f, sr, begin, count));
        const double b = std::abs (project (out, f, sr, begin + shift, count));
        return toDb (b / std::max (1.0e-12, a));
    }

    /** Mean-square of x after an RBJ band-pass (unity at the centre), per window of `win` samples. */
    std::vector<double> bandPowerSeries (const std::vector<float>& x, double f0, double q, double sr, size_t win)
    {
        const double w0 = 2.0 * kPi * f0 / sr;
        const double alpha = std::sin (w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        const double b0 = alpha / a0, b2 = -alpha / a0, a1 = -2.0 * std::cos (w0) / a0, a2 = (1.0 - alpha) / a0;
        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        std::vector<double> out;
        double acc = 0.0;
        size_t cnt = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double xi = static_cast<double> (x[i]);
            const double y = b0 * xi + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = xi; y2 = y1; y1 = y;
            acc += y * y;
            if (++cnt == win)
            {
                out.push_back (acc / static_cast<double> (win));
                acc = 0.0;
                cnt = 0;
            }
        }
        return out;
    }

    /** Gain trajectory in dB of a narrow band: out (delayed by `shift`) against in, one value per window of `win` samples. */
    std::vector<double> gainTrajectory (const std::vector<float>& in, const std::vector<float>& out, double f0, double q, double sr, size_t shift, size_t win)
    {
        std::vector<float> aligned (in.size(), 0.0f);
        for (size_t i = 0; i + shift < out.size() && i < in.size(); ++i)
            aligned[i] = out[i + shift];
        const auto pi = bandPowerSeries (in, f0, q, sr, win);
        const auto po = bandPowerSeries (aligned, f0, q, sr, win);
        // Windows that reach into the zero fill left by the alignment shift are not valid measurements.
        const size_t valid = in.size() > shift ? (in.size() - shift) / win : 0;
        std::vector<double> g (std::min (std::min (pi.size(), po.size()), valid));
        for (size_t i = 0; i < g.size(); ++i)
            g[i] = 10.0 * std::log10 (std::max (1.0e-30, po[i]) / std::max (1.0e-30, pi[i]));
        return g;
    }

    double minOf (const std::vector<double>& v, size_t from, size_t to)
    {
        double m = std::numeric_limits<double>::max();
        for (size_t i = from; i < std::min (to, v.size()); ++i)
            m = std::min (m, v[i]);
        return m;
    }

    double meanOf (const std::vector<double>& v, size_t from, size_t to)
    {
        double acc = 0.0;
        size_t n = 0;
        for (size_t i = from; i < std::min (to, v.size()); ++i, ++n)
            acc += v[i];
        return n > 0 ? acc / static_cast<double> (n) : 0.0;
    }

    size_t secondsToSamples (double seconds, double sr) { return static_cast<size_t> (seconds * sr); }

    std::vector<float> impulseResponse (Effect& fx, size_t length, int block = 512)
    {
        fx.reset();
        std::vector<float> l (length, 0.0f), r (length, 0.0f);
        l[0] = r[0] = 1.0f;
        for (size_t pos = 0; pos < length; pos += static_cast<size_t> (block))
        {
            const int len = static_cast<int> (std::min (static_cast<size_t> (block), length - pos));
            fx.process (l.data() + pos, r.data() + pos, len, nullptr, nullptr, 120.0);
        }
        return l;
    }

    size_t peakIndex (const std::vector<float>& v)
    {
        size_t best = 0;
        float bestAbs = 0.0f;
        for (size_t i = 0; i < v.size(); ++i)
            if (std::fabs (v[i]) > bestAbs)
            {
                bestAbs = std::fabs (v[i]);
                best = i;
            }
        return best;
    }

    std::uint64_t idFingerprint (EffectType type, size_t maxCount = SIZE_MAX)
    {
        std::uint64_t h = 1469598103934665603ull;   // FNV-1a over parameter ids, in order
        const auto& specs = paramSpecs (type);
        const size_t limit = std::min (specs.size(), maxCount);
        for (size_t i = 0; i < limit; ++i)
        {
            for (const char* c = specs[i].id; *c != '\0'; ++c)
            {
                h ^= static_cast<unsigned char> (*c);
                h *= 1099511628211ull;
            }
            h ^= 0xFFu;
            h *= 1099511628211ull;
        }
        return h;
    }

    /** Parameter-id fingerprints (FNV-1a over every id, in order) of the 45 effects that existed before Mr. Soother,
        captured from main at 11bb8c3. Ids and order are stored in song files, so none of them may ever change. */
    struct BaselineRow { const char* type; size_t count; std::uint64_t fingerprint; };
    const std::vector<BaselineRow>& baselineFingerprints()
    {
        static const std::vector<BaselineRow> rows {
        { "eq", 76, 11480078056806646593ull },
        { "studioEq", 98, 16644950226046179544ull },
        { "mrFabPi", 454, 5032473868162789980ull },
        { "mrToneEq", 6, 9764703008117984074ull },
        { "mrToneShaper", 3, 3135929329059655951ull },
        { "mrPoorManTec", 8, 6167531203829352089ull },
        { "mrSolidEq", 18, 12064518184881419653ull },
        { "filter", 4, 10869490817005429373ull },
        { "compressor", 12, 17218230620630747271ull },
        { "fetCompressor", 10, 17142449802261039952ull },
        { "optoLeveler", 7, 6625591547346824809ull },
        { "mrGlue", 7, 15091373398809182570ull },
        { "mrMuComp", 8, 7964125730745525231ull },
        { "mrDiodeCrush", 8, 9443394422227749509ull },
        { "mrCompero", 23, 7994922219531420138ull },
        { "mrOss", 14, 10784713430931767633ull },
        { "mrBritie", 34, 1018230234786521434ull },
        { "mrMultiComp", 25, 12540317616844333060ull },
        { "mrVocalRider", 11, 7855877925169388458ull }, // 0..8 preserved identically; 9..10 (outputDb, musicSense) appended in v5.1
        { "gate", 5, 111941213639742266ull },
        { "limiter", 3, 271168671624503431ull },
        { "deEsser", 5, 14351313137343152412ull },
        { "transientShaper", 4, 10824890480067233043ull },
        { "softClipper", 6, 15973949819241932828ull },
        { "spaceReverb", 10, 18369365346916544902ull },
        { "echoDelay", 17, 12868830063057802077ull },
        { "reverb", 39, 15617852641657041898ull },
        { "delay", 7, 7131055031121144542ull },
        { "mrSpectralDelay", 19, 421816456355571574ull }, // 0..17 preserved identically; 18 (outputGainDb) appended in v5.1
        { "mrGranular", 8, 11595045061967718152ull },
        { "chorus", 4, 7525656335978042071ull },
        { "mrDoubler", 9, 4818259206865464909ull },
        { "mrFlanger", 8, 2216306765254214959ull },
        { "mrTremolo", 9, 17602127146690317727ull },
        { "phaser", 5, 2062937421960091603ull },
        { "saturator", 5, 9953721253008759925ull },
        { "mrTape", 8, 17192110701552453232ull },
        { "mrMachinist", 7, 7140675983377239099ull },
        { "mrBoss", 6, 3690716585964789355ull },
        { "mrAmp", 15, 4347652098455673951ull },
        { "pitchShift", 4, 1687349058284348746ull },
        { "mrAutoPitch", 28, 4441289013898404065ull }, // 0..26 preserved identically; 27 (vocalProfile) appended in v5.1
        { "mrDenoise", 34, 3734405090607511963ull },
        { "mrTuner", 2, 9809342244189893267ull },
        { "mrUtility", 22, 17963704028773605705ull },
        };
        return rows;
    }

    /** A busy stereo program: decorrelated pink beds with a few steady and moving partials. */
    Stereo program (size_t n, double sr, std::uint32_t seed = 11u, double level = 0.12)
    {
        Stereo s { pinkNoise (n, seed, level), pinkNoise (n, seed + 7u, level) };
        addInto (s.l, sineVec (n, 440.0, 0.10, sr));
        addInto (s.r, sineVec (n, 660.0, 0.08, sr, 0.7));
        addInto (s.l, sineVec (n, 3150.0, 0.06, sr));
        addInto (s.r, sineVec (n, 5200.0, 0.05, sr, 0.3));
        return s;
    }
}

// =================================================================================================
// Registration, specification and parameter table
// =================================================================================================
TEST_CASE ("Mr. Soother is registered with stable ids, aliases, display name and side-chain support", "[dsp][mrSoother][soother]")
{
    CHECK (std::string (toString (EffectType::mrSoother)) == "mrSoother");
    CHECK (std::string (displayName (EffectType::mrSoother)) == "Mr. Soother");
    CHECK (effectTypeFromString ("mrSoother") == EffectType::mrSoother);
    CHECK (effectTypeFromString ("mr_soother") == EffectType::mrSoother);
    CHECK (effectTypeFromString ("native:mr_soother") == EffectType::mrSoother);
    CHECK (supportsSidechain (EffectType::mrSoother));
    CHECK (allEffectTypes.size() == 47);
    CHECK (maxParams >= soo::paramCount);

    // The description feeds search; it must not collide with the compressor and vintage searches.
    std::string d = describe (EffectType::mrSoother);
    std::transform (d.begin(), d.end(), d.begin(), [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });
    CHECK_FALSE (d.empty());
    CHECK (d.find ("comp") == std::string::npos);
    CHECK (d.find ("vintage") == std::string::npos);
    for (const unsigned char c : d)
        CHECK ((c >= 0x20 && c <= 0x7E));

    // Every effect id is unique and round-trips; no earlier id changed.
    std::set<std::string> ids;
    for (const auto type : allEffectTypes)
    {
        const std::string id = toString (type);
        INFO (id);
        CHECK (ids.insert (id).second);
        CHECK (effectTypeFromString (id) == type);
        CHECK_FALSE (std::string (displayName (type)).empty());
    }
    for (const char* older : { "eq", "studioEq", "deEsser", "mrDenoise", "mrFabPi", "mrBoss", "mrMachinist", "mrBritie", "mrCompero", "mrOss" })
        CHECK (ids.count (older) == 1);

    // The effect is created with its own defaults and the documented latency.
    auto fx = createEffect (EffectType::mrSoother);
    REQUIRE (fx != nullptr);
    CHECK (fx->type() == EffectType::mrSoother);
    const auto& specs = paramSpecs (EffectType::mrSoother);
    REQUIRE (specs.size() == 80);
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (fx->param (static_cast<int> (i)) == Approx (specs[i].defaultValue));
    fx->prepare (48000.0, 512);
    commit (*fx);
    CHECK (fx->latencySamples() == 1024);
}

TEST_CASE ("Mr. Soother exposes exactly 80 parameters with the specified ids, ranges, defaults and choices", "[dsp][mrSoother][soother]")
{
    struct Row { const char* id; float lo, hi, def; bool log; bool toggle; int choices; };
    static const Row globals[] {
        { "mode", 0, 1, 0, false, false, 2 },         { "depth", 0, 100, 44, false, false, 0 },
        { "detail", 0, 100, 68, false, false, 0 },    { "attackMs", 1, 100, 9, true, false, 0 },
        { "releaseMs", 20, 600, 105, true, false, 0 }, { "tiltDetailLo", -40, 40, -18, false, false, 0 },
        { "tiltDetailHi", -40, 40, 20, false, false, 0 }, { "tiltAttackLo", -2, 2, 0.5f, false, false, 0 },
        { "tiltAttackHi", -2, 2, -0.5f, false, false, 0 }, { "tiltReleaseLo", -2, 2, 0.4f, false, false, 0 },
        { "tiltReleaseHi", -2, 2, -0.4f, false, false, 0 }, { "lowHz", 20, 20000, 250, true, false, 0 },
        { "highHz", 20, 20000, 15000, true, false, 0 }, { "stereoMode", 0, 1, 0, false, false, 2 },
        { "link", 0, 100, 100, false, false, 0 },     { "focus", -100, 100, 0, false, false, 0 },
        { "keyMode", 0, 1, 0, false, false, 2 },      { "maxCutDb", 0, 12, 4, false, false, 0 },
        { "wetTrimDb", -12, 12, 0, false, false, 0 }, { "mix", 0, 100, 92, false, false, 0 },
        { "outDb", -12, 12, 0, false, false, 0 },     { "quality", 0, 2, 0, false, false, 3 },
        { "phase", 0, 1, 0, false, false, 2 },        { "lowLatency", 0, 1, 0, false, true, 0 } };

    const auto& specs = paramSpecs (EffectType::mrSoother);
    REQUIRE (specs.size() == 80);
    CHECK (soo::paramCount == 80);
    CHECK (soo::specs().size() == 80);
    REQUIRE (std::size (globals) == 24);

    std::set<std::string> seen;
    for (size_t i = 0; i < specs.size(); ++i)
    {
        const auto& s = specs[i];
        INFO (s.id);
        CHECK (seen.insert (s.id).second);
        CHECK (paramIndex (EffectType::mrSoother, s.id) == static_cast<int> (i));
        CHECK (s.min < s.max);
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
        CHECK_FALSE (std::string (s.name).empty());
        for (const unsigned char c : std::string (s.id) + s.name + s.unit)
            CHECK ((c >= 0x20 && c <= 0x7E));
    }

    for (size_t i = 0; i < 24; ++i)
    {
        const auto& r = globals[i];
        const auto& s = specs[i];
        INFO (r.id);
        CHECK (std::string (s.id) == r.id);
        CHECK (s.min == Approx (r.lo));
        CHECK (s.max == Approx (r.hi));
        CHECK (s.defaultValue == Approx (r.def));
        CHECK (s.logarithmic == r.log);
        CHECK (s.toggle == r.toggle);
        CHECK (choiceCount (s) == r.choices);
    }
    CHECK (paramIndex (EffectType::mrSoother, "mode") == soo::modeIndex);
    CHECK (paramIndex (EffectType::mrSoother, "lowLatency") == soo::lowLatencyIndex);
    CHECK (choiceName (specs[soo::modeIndex], 1.0f) == "Hard");
    CHECK (choiceName (specs[soo::stereoModeIndex], 1.0f) == "M/S");

    // 8 fixed slots of 7 fields.
    for (int b = 0; b < 8; ++b)
    {
        const float defEnabled = b < 2 ? 1.0f : 0.0f;
        const float defFreq = b == 0 ? 4800.0f : b == 1 ? 7200.0f : 1000.0f;
        const float defSens = b == 0 ? 5.0f : b == 1 ? 3.0f : 0.0f;
        const float defQ = b == 0 ? 1.35f : b == 1 ? 1.7f : 1.0f;
        struct Field { const char* suffix; int offset; float lo, hi, def; bool log; bool toggle; int choices; };
        const Field fields[] {
            { "enabled", soo::bEnabled, 0, 1, defEnabled, false, true, 0 }, { "shape", soo::bShape, 0, 7, 0, false, false, 8 },
            { "freq", soo::bFreq, 20, 20000, defFreq, true, false, 0 },     { "sens", soo::bSens, -12, 12, defSens, false, false, 0 },
            { "q", soo::bQ, 0.3f, 12, defQ, true, false, 0 },               { "slope", soo::bSlope, 6, 48, 12, false, false, 0 },
            { "focus", soo::bFocus, -100, 100, 0, false, false, 0 } };
        for (const auto& f : fields)
        {
            char id[32];
            std::snprintf (id, sizeof id, "b%02d_%s", b + 1, f.suffix);
            INFO (id);
            const int index = soo::bandParam (b, f.offset);
            REQUIRE (index == 24 + 7 * b + f.offset);
            const auto& s = specs[static_cast<size_t> (index)];
            CHECK (std::string (s.id) == id);
            CHECK (s.min == Approx (f.lo));
            CHECK (s.max == Approx (f.hi));
            CHECK (s.defaultValue == Approx (f.def));
            CHECK (s.logarithmic == f.log);
            CHECK (s.toggle == f.toggle);
            CHECK (choiceCount (s) == f.choices);
        }
    }

    // Out-of-range and non-finite writes are bounded; the stored value is always inside the spec.
    auto fx = createEffect (EffectType::mrSoother);
    for (size_t i = 0; i < specs.size(); ++i)
    {
        fx->setParam (static_cast<int> (i), 1.0e9f);
        CHECK (fx->param (static_cast<int> (i)) == specs[i].max);
        fx->setParam (static_cast<int> (i), -1.0e9f);
        CHECK (fx->param (static_cast<int> (i)) == specs[i].min);
        const float before = fx->param (static_cast<int> (i));
        fx->setParam (static_cast<int> (i), std::numeric_limits<float>::quiet_NaN());
        fx->setParam (static_cast<int> (i), std::numeric_limits<float>::infinity());
        CHECK (fx->param (static_cast<int> (i)) == before);
    }
}

// =================================================================================================
// T01: identity, null tests and existing sessions
// =================================================================================================
TEST_CASE ("Mr. Soother T01 I00 Clean reference nulls against the latency-aligned dry below -100 dBFS", "[dsp][mrSoother][soother]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        INFO ("sample rate " << sr);
        auto fx = makeFx (sr);
        loadPreset (*fx, "I00");
        commit (*fx);
        const int lat = fx->latencySamples();
        CHECK (lat == soo::latencyFor (sr, false));

        auto in = program (secondsToSamples (1.2, sr), sr);
        const float peak = std::max (peakOf (in.l), peakOf (in.r));
        REQUIRE (peak < 0.95f);
        const auto out = processed (*fx, in, 256);
        REQUIRE (allFinite (out.l));
        REQUIRE (allFinite (out.r));
        const size_t from = secondsToSamples (0.1, sr), to = in.size() - static_cast<size_t> (lat) - 1;
        const float dl = maxDiff (out.l, in.l, static_cast<size_t> (lat), from, to);
        const float dr = maxDiff (out.r, in.r, static_cast<size_t> (lat), from, to);
        INFO ("residual L " << toDb (dl) << " dBFS, R " << toDb (dr) << " dBFS");
        CHECK (dl < kNull100);
        CHECK (dr < kNull100);
    }
}

TEST_CASE ("Mr. Soother T01 Mix 0 at unity output and a settled bypass both null against the aligned dry", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    auto in = program (secondsToSamples (1.5, sr), sr);

    SECTION ("Mix 0 with a strong, fast and deep cut")
    {
        Cfg c;
        c.depth = 100.0f; c.detail = 90.0f; c.maxCutDb = 12.0f; c.attackMs = 2.0f; c.mix = 0.0f;
        auto fx = makeFx (c);
        const int lat = fx->latencySamples();
        const auto out = processed (*fx, in);
        const size_t from = secondsToSamples (0.25, sr), to = in.size() - static_cast<size_t> (lat) - 1;
        CHECK (maxDiff (out.l, in.l, static_cast<size_t> (lat), from, to) < kNull100);
        CHECK (maxDiff (out.r, in.r, static_cast<size_t> (lat), from, to) < kNull100);
    }

    SECTION ("host bypass is the aligned unity dry and keeps the latency")
    {
        Cfg c;
        c.depth = 100.0f; c.detail = 90.0f; c.maxCutDb = 12.0f;
        auto fx = makeFx (c);
        const int lat = fx->latencySamples();
        soo::setBypass (*fx, true);
        CHECK (soo::isBypassed (*fx));
        CHECK (fx->latencySamples() == lat);
        const auto out = processed (*fx, in);
        const size_t from = secondsToSamples (0.25, sr), to = in.size() - static_cast<size_t> (lat) - 1;
        CHECK (maxDiff (out.l, in.l, static_cast<size_t> (lat), from, to) < kNull100);
        CHECK (maxDiff (out.r, in.r, static_cast<size_t> (lat), from, to) < kNull100);
        CHECK (soo::readTelemetry (*fx).bypassed);

        // Switching back to active processing really processes again.
        soo::setBypass (*fx, false);
        auto again = in;
        const auto out2 = processed (*fx, again);
        double diff = 0.0;
        for (size_t i = secondsToSamples (1.0, sr); i < in.size() - static_cast<size_t> (lat); ++i)
            diff = std::max (diff, static_cast<double> (std::fabs (out2.l[i + static_cast<size_t> (lat)] - in.l[i])));
        CHECK (diff > 1.0e-3);
    }

    SECTION ("the tracking path nulls too, with zero latency")
    {
        Cfg c;
        c.depth = 100.0f; c.maxCutDb = 12.0f; c.mix = 0.0f; c.lowLatency = 1.0f;
        auto fx = makeFx (c);
        CHECK (fx->latencySamples() == 0);
        const auto out = processed (*fx, in);
        CHECK (maxDiff (out.l, in.l, 0, secondsToSamples (0.25, sr), in.size()) < kNull100);
        CHECK (maxDiff (out.r, in.r, 0, secondsToSamples (0.25, sr), in.size()) < kNull100);
    }
}

TEST_CASE ("Mr. Soother T01 wet plus Delta equals the aligned dry below -100 dBFS", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    // A pink bed with two prominent partials, so that the cut is real.
    const size_t n = secondsToSamples (1.6, sr);
    Stereo in { pinkNoise (n, 21u, 0.05), pinkNoise (n, 22u, 0.05) };
    addInto (in.l, sineVec (n, 3200.0, 0.08, sr));
    addInto (in.r, sineVec (n, 3200.0, 0.08, sr, 0.4));
    addInto (in.l, sineVec (n, 6100.0, 0.05, sr));

    for (const int phase : { 0, 1 })
    {
        for (const int quality : { 0, 2 })
        {
            INFO ("phase " << phase << " quality " << quality);
            Cfg c;
            c.depth = 90.0f; c.maxCutDb = 9.0f; c.mix = 100.0f; c.phase = static_cast<float> (phase); c.quality = static_cast<float> (quality);
            auto fx = makeFx (c);
            const int lat = fx->latencySamples();
            REQUIRE (lat == 1024);

            const auto wet = processed (*fx, in);
            fx->reset();
            soo::setAuditionMode (*fx, soo::AuditionMode::delta);
            const auto delta = processed (*fx, in);
            CHECK (soo::auditionMode (*fx) == soo::AuditionMode::delta);
            REQUIRE (allFinite (delta.l));

            const size_t from = secondsToSamples (0.4, sr), to = n - static_cast<size_t> (lat) - 1;
            float worst = 0.0f, removed = 0.0f;
            for (size_t i = from; i < to; ++i)
            {
                const size_t o = i + static_cast<size_t> (lat);
                worst = std::max (worst, std::fabs (wet.l[o] + delta.l[o] - in.l[i]));
                worst = std::max (worst, std::fabs (wet.r[o] + delta.r[o] - in.r[i]));
                removed = std::max (removed, std::fabs (delta.l[o]));
            }
            INFO ("worst " << toDb (worst) << " dBFS, largest removed sample " << removed);
            CHECK (worst < kNull100);
            CHECK (removed > 1.0e-3f);   // the cut really removed something, so the identity is not vacuous
        }
    }
}

TEST_CASE ("Mr. Soother T01 leaves Studio EQ F06 and Mr Denoise sessions untouched: ids, latency, determinism", "[dsp][mrSoother][soother][regression]")
{
    constexpr double sr = 48000.0;

    // Studio EQ: 98 parameters, the F06 toggle defaults off with zero latency and reports exactly 1024 when on.
    const auto& eqSpecs = paramSpecs (EffectType::studioEq);
    CHECK (eqSpecs.size() == 98);
    CHECK (std::string (studioEq::specs()[static_cast<size_t> (studioEq::resEnabledIndex)].id) == "resEnabled");
    CHECK (paramIndex (EffectType::studioEq, "resEnabled") == studioEq::resEnabledIndex);
    CHECK (studioEq::resLatency == 1024);

    const auto input = program (secondsToSamples (0.8, sr), sr, 31u);
    std::array<Stereo, 2> eqOut;
    for (const int enabled : { 0, 1 })
    {
        INFO ("F06 resEnabled " << enabled);
        auto a = createEffect (EffectType::studioEq);
        auto b = createEffect (EffectType::studioEq);
        for (auto* fx : { a.get(), b.get() })
        {
            fx->prepare (sr, 512);
            fx->setParam (studioEq::resEnabledIndex, static_cast<float> (enabled));
        }
        Stereo l1 = input, l2 = input;
        run (*a, l1);
        run (*b, l2);
        CHECK (a->latencySamples() == (enabled != 0 ? studioEq::resLatency : 0));
        CHECK (b->latencySamples() == a->latencySamples());
        REQUIRE (allFinite (l1.l));
        REQUIRE (allFinite (l1.r));
        CHECK (l1.l == l2.l);   // deterministic: two fresh instances render the same samples
        CHECK (l1.r == l2.r);
        eqOut[static_cast<size_t> (enabled)] = l1;
    }
    CHECK (peakOf (eqOut[1].l) > 0.01f);

    // Mr Denoise: its exact reported 1024-sample latency and a deterministic, finite render.
    {
        auto a = createEffect (EffectType::mrDenoise);
        auto b = createEffect (EffectType::mrDenoise);
        for (auto* fx : { a.get(), b.get() })
            fx->prepare (sr, 512);
        CHECK (a->latencySamples() == mrDenoise::reportedLatencySamples);
        CHECK (mrDenoise::reportedLatencySamples == 1024);
        Stereo l1 = input, l2 = input;
        run (*a, l1);
        run (*b, l2);
        REQUIRE (allFinite (l1.l));
        CHECK (l1.l == l2.l);
        CHECK (l1.r == l2.r);
    }

    // Parameter id lists of every older effect are unchanged (their order and spelling are stored in song files).
    CHECK (baselineFingerprints().size() == 45);
    for (const auto& row : baselineFingerprints())
    {
        INFO (row.type);
        const auto type = effectTypeFromString (row.type);
        REQUIRE (type.has_value());
        if (*type == EffectType::deEsser)
        {
            // Mr De-esser v5.1 preserves the exact 5 legacy parameter IDs in indices 0..4 and appends neutral extensions.
            CHECK (paramSpecs (*type).size() >= row.count);
            CHECK (idFingerprint (*type, row.count) == row.fingerprint);
        }
        else
        {
            CHECK (paramSpecs (*type).size() == row.count);
            CHECK (idFingerprint (*type) == row.fingerprint);
        }
    }

    // Running Mr. Soother in the same process does not disturb either effect: render Studio EQ again afterwards.
    {
        auto soother = makeFx (Cfg {});
        auto in = input;
        run (*soother, in);
        auto a = createEffect (EffectType::studioEq);
        a->prepare (sr, 512);
        a->setParam (studioEq::resEnabledIndex, 1.0f);
        Stereo l1 = input;
        run (*a, l1);
        CHECK (l1.l == eqOut[1].l);
        CHECK (l1.r == eqOut[1].r);
    }
}

// =================================================================================================
// T02: tracking and selectivity
// =================================================================================================
namespace
{
    /** A pink bed (RMS 0.05) with one partial 12 dB above it in the third of an octave around the partial. */
    Stereo pinkWithTone (size_t n, double sr, double f, std::uint32_t seed = 41u, double bedRms = 0.05, double dbAbove = 12.0)
    {
        Stereo s = dualMono (pinkNoise (n, seed, bedRms));
        const auto tone = sineVec (n, f, toneAmpAbovePink (bedRms, dbAbove), sr);
        addInto (s.l, tone);
        addInto (s.r, tone);
        return s;
    }
}

TEST_CASE ("Mr. Soother T02 steady tones 12 dB over pink noise are cut at least 3 dB and nothing an octave away is", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    Cfg c;   // Soft, 70 % Depth, 80 % Detail, 6 dB cap, full window, no tilt
    REQUIRE (c.mode == 0.0f);
    for (const double f : { 2500.0, 4000.0, 7000.0 })
    {
        INFO ("tone " << f << " Hz");
        auto fx = makeFx (c);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto in = pinkWithTone (secondsToSamples (1.8, sr), sr, f);
        const auto out = processed (*fx, in);
        REQUIRE (allFinite (out.l));

        const size_t begin = secondsToSamples (1.2, sr);
        const double local = gainAt (in.l, out.l, f, sr, lat, begin, 0.5);
        INFO ("local gain " << local << " dB");
        CHECK (local <= -3.0);
        CHECK (local >= -(6.0 + 0.3));   // the 6 dB cap holds
        CHECK (gainAt (in.r, out.r, f, sr, lat, begin, 0.5) == Approx (local).margin (0.05));

        const double below = gainAt (in.l, out.l, f * 0.5, sr, lat, begin, 0.5);
        const double above = gainAt (in.l, out.l, f * 2.0, sr, lat, begin, 0.5);
        INFO ("one octave below " << below << " dB, above " << above << " dB");
        CHECK (below >= -1.0);
        CHECK (above >= -1.0);
    }
}

TEST_CASE ("Mr. Soother T02 tracks a tone that moves from 2.5 to 7 kHz and releases the frequency it left", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const std::array<double, 4> freqs { 2500.0, 3500.0, 5000.0, 7000.0 };
    const size_t seg = secondsToSamples (1.4, sr), n = seg * freqs.size();
    Stereo in = dualMono (pinkNoise (n, 51u, 0.05));
    for (size_t k = 0; k < freqs.size(); ++k)
    {
        auto tone = sineVec (seg, freqs[k], toneAmpAbovePink (0.05, 12.0), sr);
        const size_t fade = secondsToSamples (0.004, sr);
        for (size_t i = 0; i < fade; ++i)
        {
            const float g = static_cast<float> (i) / static_cast<float> (fade);
            tone[i] *= g;
            tone[seg - 1 - i] *= g;
        }
        addInto (in.l, tone, k * seg);
        addInto (in.r, tone, k * seg);
    }
    auto fx = makeFx (Cfg {});
    const size_t lat = static_cast<size_t> (fx->latencySamples());
    const auto out = processed (*fx, in);
    REQUIRE (allFinite (out.l));

    for (size_t k = 0; k < freqs.size(); ++k)
    {
        INFO ("segment " << k << " tone " << freqs[k] << " Hz");
        const size_t begin = k * seg + secondsToSamples (0.9, sr);
        CHECK (gainAt (in.l, out.l, freqs[k], sr, lat, begin, 0.4) <= -3.0);
        if (k > 0)   // the cut has left the previous frequency
            CHECK (gainAt (in.l, out.l, freqs[k - 1], sr, lat, begin, 0.4) >= -1.0);
    }
}

TEST_CASE ("Mr. Soother T02 recovers smoothly when the tone stops, and Depth 0 is an exact zero reduction", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t half = secondsToSamples (1.5, sr), n = half * 2;

    SECTION ("smooth recovery")
    {
        Stereo in = dualMono (pinkNoise (n, 61u, 0.05));
        addInto (in.l, sineVec (half, 5000.0, toneAmpAbovePink (0.05, 12.0), sr));
        in.r = in.l;
        auto fx = makeFx (Cfg {});
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto out = processed (*fx, in);
        const size_t win = secondsToSamples (0.05, sr);
        const auto g = gainTrajectory (in.l, out.l, 5000.0, 6.0, sr, lat, win);
        const size_t stopWindow = half / win;
        REQUIRE (g.size() > stopWindow + 20);
        INFO ("gain while the tone is present " << g[stopWindow - 3] << " dB");
        CHECK (g[stopWindow - 3] <= -3.0);
        for (size_t k = stopWindow + 1; k + 1 < g.size(); ++k)
        {
            INFO ("window " << k << ": " << g[k] << " -> " << g[k + 1]);
            CHECK (std::fabs (g[k + 1] - g[k]) <= 3.5);   // no jump while recovering
            CHECK (g[k + 1] >= g[k] - 1.0);              // and no new dip
        }
        CHECK (meanOf (g, g.size() - 4, g.size()) >= -1.0);
    }

    SECTION ("Depth 0 applies exactly zero reduction")
    {
        Cfg c;
        c.depth = 0.0f; c.maxCutDb = 12.0f;
        auto in = pinkWithTone (n, sr, 5000.0, 62u, 0.05, 24.0);
        auto fx = makeFx (c);
        const int lat = fx->latencySamples();
        const auto out = processed (*fx, in);
        CHECK (maxDiff (out.l, in.l, static_cast<size_t> (lat), secondsToSamples (0.1, sr), n - static_cast<size_t> (lat) - 1) < kNull100);
        CHECK (soo::readTelemetry (*fx).deepestCutDb == Approx (0.0f).margin (1.0e-6));
        CHECK (fx->gainReductionDb() == Approx (0.0f).margin (1.0e-6));
    }
}

TEST_CASE ("Mr. Soother T02 positive sensitivity never boosts program audio", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (2.0, sr);
    const auto in = program (n, sr, 71u);
    for (const int hard : { 0, 1 })
    {
        for (const int stereoMode : { 0, 1 })
        {
            INFO ("mode " << hard << " stereo " << stereoMode);
            Cfg c;
            c.mode = static_cast<float> (hard); c.depth = 100.0f; c.detail = 60.0f; c.maxCutDb = 12.0f; c.stereoMode = static_cast<float> (stereoMode);
            auto fx = makeFx (c);
            const size_t lat = static_cast<size_t> (fx->latencySamples());
            const std::array<double, 8> freqs { 90.0, 250.0, 700.0, 1500.0, 3150.0, 5200.0, 9000.0, 14000.0 };
            for (int b = 0; b < 8; ++b)
                setBand (*fx, b, soo::Shape::bell, static_cast<float> (freqs[static_cast<size_t> (b)]), 12.0f, 1.0f);
            commit (*fx);
            const auto out = processed (*fx, in);
            REQUIRE (allFinite (out.l));
            REQUIRE (allFinite (out.r));

            // Overall energy never rises (a small allowance covers the phase change of a cut).
            const double inRms = rmsOf (in.l, secondsToSamples (0.5, sr), n - lat) + rmsOf (in.r, secondsToSamples (0.5, sr), n - lat);
            std::vector<float> shiftedL (out.l.begin() + static_cast<long> (lat), out.l.end()), shiftedR (out.r.begin() + static_cast<long> (lat), out.r.end());
            const double outRms = rmsOf (shiftedL, secondsToSamples (0.5, sr), n - lat) + rmsOf (shiftedR, secondsToSamples (0.5, sr), n - lat);
            CHECK (outRms <= inRms * 1.003);

            // No narrow band ever rises, window by window.
            for (const double f : freqs)
            {
                const auto g = gainTrajectory (in.l, out.l, f, 4.0, sr, lat, secondsToSamples (0.1, sr));
                INFO ("band " << f << " Hz");
                for (size_t k = 5; k + 1 < g.size(); ++k)
                    CHECK (g[k] <= 0.5);
                CHECK (meanOf (g, 5, g.size() - 1) <= 0.05);
            }

            const auto tel = soo::readTelemetry (*fx);
            CHECK (tel.deepestCutDb >= 0.0f);
            for (int i = 0; i < soo::spectrumPoints; ++i)
            {
                CHECK (std::isfinite (tel.cutDb0[static_cast<size_t> (i)]));
                CHECK (tel.cutDb0[static_cast<size_t> (i)] >= -1.0e-4f);
                CHECK (tel.cutDb1[static_cast<size_t> (i)] >= -1.0e-4f);
            }
            CHECK (fx->gainReductionDb() <= 0.0f);
        }
    }
}

// =================================================================================================
// T03: bass and transients
// =================================================================================================
namespace
{
    /** Amplitude of a sine that sits `dbAbove` dB above the pink bed inside one analysis bin of width binHz. */
    double toneAmpPerBin (double bedRms, double f, double binHz, double dbAbove)
    {
        const double psd = bedRms * bedRms / (10.0 * std::log (2.0) * f);   // W per Hz of a pink bed spanning ten octaves
        return std::sqrt (2.0 * psd * binHz * std::pow (10.0, dbAbove / 10.0));
    }

    struct BassResult { double cut53, cut78; };

    BassResult bassRun (bool promote53, double sr = 48000.0)
    {
        const size_t n = secondsToSamples (3.0, sr);
        const double bin = sr / 4.0 / 1024.0;   // the 4x-decimated low-band analysis bin, about 11.7 Hz at 48 kHz
        Stereo in = dualMono (pinkNoise (n, 81u, 0.05));
        const double strong = toneAmpPerBin (0.05, promote53 ? 53.0 : 78.0, bin, 24.0);
        const double weak = toneAmpPerBin (0.05, promote53 ? 78.0 : 53.0, bin, 0.0);
        const auto t53 = sineVec (n, 53.0, promote53 ? strong : weak, sr);
        const auto t78 = sineVec (n, 78.0, promote53 ? weak : strong, sr, 0.9);
        addInto (in.l, t53);
        addInto (in.l, t78);
        in.r = in.l;
        Cfg c;
        c.depth = 80.0f; c.detail = 80.0f; c.lowHz = 20.0f; c.highHz = 500.0f; c.maxCutDb = 6.0f;
        auto fx = makeFx (c, sr);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto out = processed (*fx, in);
        REQUIRE (allFinite (out.l));
        const size_t begin = secondsToSamples (1.9, sr);
        return { gainAt (in.l, out.l, 53.0, sr, lat, begin, 1.0), gainAt (in.l, out.l, 78.0, sr, lat, begin, 1.0) };
    }
}

TEST_CASE ("Mr. Soother T03 the 4x-decimated low-band analyzer separates sustained 53 Hz and 78 Hz bass notes", "[dsp][mrSoother][soother]")
{
    SECTION ("a prominent 53 Hz note is cut and a bed-level 78 Hz note is (nearly) left alone")
    {
        const auto r = bassRun (true);
        INFO ("53 Hz " << r.cut53 << " dB, 78 Hz " << r.cut78 << " dB");
        CHECK (r.cut53 <= -3.0);
        CHECK (r.cut78 >= -2.5);
    }
    SECTION ("a prominent 78 Hz note is cut and a bed-level 53 Hz note is left alone")
    {
        const auto r = bassRun (false);
        INFO ("53 Hz " << r.cut53 << " dB, 78 Hz " << r.cut78 << " dB");
        CHECK (r.cut78 <= -3.0);
        CHECK (r.cut53 >= -2.5);
    }
}

TEST_CASE ("Mr. Soother T03 R07 compares the G and N tilt profiles on 140 Hz bursts over a sustained 2 kHz partial", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (3.0, sr);
    Stereo in = dualMono (pinkNoise (n, 91u, 0.01));
    std::vector<float> bursts (n, 0.0f);
    const size_t period = secondsToSamples (0.5, sr), on = secondsToSamples (0.06, sr);
    for (size_t start = secondsToSamples (0.25, sr); start + on < n; start += period)
    {
        const auto b = sineVec (on, 140.0, 0.3, sr);
        for (size_t i = 0; i < on; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * static_cast<double> (i) / static_cast<double> (on));   // Hann edges
            bursts[start + i] = static_cast<float> (b[i] * w);
        }
    }
    addInto (in.l, bursts);
    addInto (in.l, sineVec (n, 2000.0, 0.1, sr));
    in.r = in.l;

    struct Profile { double burstDb = 0.0; double sustainDb = 0.0; Stereo render; };
    // profile 0 = N (no tilt), 1 = G (as shipped), 2 = N with the low-band attack slowed by two octaves
    auto measure = [&] (int profile)
    {
        auto fx = makeFx (sr);
        loadPreset (*fx, "R07");
        if (profile != 1)
            for (const int index : { soo::tiltDetailLoIndex, soo::tiltDetailHiIndex, soo::tiltAttackLoIndex, soo::tiltAttackHiIndex, soo::tiltReleaseLoIndex, soo::tiltReleaseHiIndex })
                fx->setParam (index, 0.0f);
        if (profile == 2)
            fx->setParam (soo::tiltAttackLoIndex, 2.0f);
        commit (*fx);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto out = processed (*fx, in);
        REQUIRE (allFinite (out.l));
        // The 140 Hz component of every burst after the first, in against out.
        double accIn = 0.0, accOut = 0.0;
        for (size_t start = secondsToSamples (0.25, sr) + period; start + on < n - lat; start += period)
        {
            accIn += std::norm (project (in.l, 140.0, sr, start, on));
            accOut += std::norm (project (out.l, 140.0, sr, start + lat, on));
        }        Profile p;
        p.burstDb = 10.0 * std::log10 (std::max (1.0e-30, accOut) / std::max (1.0e-30, accIn));
        p.sustainDb = gainAt (in.l, out.l, 2000.0, sr, lat, secondsToSamples (2.0, sr), 0.5);
        p.render = out;
        return p;
    };
    const auto g = measure (1);
    const auto nProfile = measure (0);
    const auto slowAttack = measure (2);
    INFO ("G: bursts " << g.burstDb << " dB, 2 kHz " << g.sustainDb << " dB; N: bursts " << nProfile.burstDb << " dB, 2 kHz " << nProfile.sustainDb
          << " dB; N with +2 octaves of low attack: bursts " << slowAttack.burstDb << " dB");
    CHECK (g.sustainDb <= -1.0);          // the sustained partial is treated under every profile
    CHECK (nProfile.sustainDb <= -1.0);
    CHECK (g.burstDb <= 0.1);             // and no profile boosts a burst
    CHECK (nProfile.burstDb <= 0.1);
    CHECK (slowAttack.burstDb <= 0.1);
    // The tilt really changes the sound: G and N render different audio...
    CHECK (maxDiff (g.render.l, nProfile.render.l, 0, secondsToSamples (0.5, sr), n) > 1.0e-3f);
    // ...and a slower low-band attack lets more of each short burst through than N does.
    CHECK (slowAttack.burstDb >= nProfile.burstDb + 0.3);
    // G keeps the sustained partial exactly as N treats it (its tilts only reshape the low band).
    CHECK (g.sustainDb == Approx (nProfile.sustainDb).margin (0.5));
}

TEST_CASE ("Mr. Soother T03 leaves no lasting suppression after silence", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    for (const int lowLatency : { 0, 1 })
    {
        INFO ("tracking path " << lowLatency);
        Cfg c;
        c.depth = 100.0f; c.maxCutDb = 12.0f; c.releaseMs = 300.0f; c.lowLatency = static_cast<float> (lowLatency);
        auto used = makeFx (c);
        auto fresh = makeFx (c);

        auto loud = pinkWithTone (secondsToSamples (2.0, sr), sr, 3000.0, 101u, 0.05, 24.0);
        run (*used, loud);
        CHECK (soo::readTelemetry (*used).deepestCutDb > 3.0f);   // there was something to recover from

        const size_t silentSamples = secondsToSamples (3.0, sr);
        Stereo silence { std::vector<float> (silentSamples, 0.0f), std::vector<float> (silentSamples, 0.0f) };
        run (*used, silence);
        if (lowLatency == 0)   // the display estimate has largely relaxed (the audio is compared against a fresh instance below)
            CHECK (soo::readTelemetry (*used).deepestCutDb < 3.0f);
        // Silence in, silence out: after the delayed program tail has played out there is no residue and no noise.
        for (size_t i = secondsToSamples (0.15, sr); i < silentSamples; ++i)
            REQUIRE (std::fabs (silence.l[i]) < kNull100);   // below -100 dBFS

        const auto probe = dualMono (pinkNoise (secondsToSamples (1.0, sr), 102u, 0.05));
        const auto a = processed (*used, probe);
        const auto b = processed (*fresh, probe);
        const size_t from = secondsToSamples (0.5, sr), to = probe.size();
        const double da = toDb (rmsOf (a.l, from, to)), db = toDb (rmsOf (b.l, from, to));
        INFO ("after silence " << da << " dBFS, fresh " << db << " dBFS");
        CHECK (std::fabs (da - db) < 0.5);
    }
}

// =================================================================================================
// T04: stereo
// =================================================================================================
TEST_CASE ("Mr. Soother T04 identical, mono, L-only, R-only and anti-phase input keep their image", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (1.8, sr);
    const double f = 3150.0;
    const auto m = pinkWithTone (n, sr, f, 111u).l;
    const size_t begin = secondsToSamples (1.2, sr);

    for (const int stereoMode : { 0, 1 })
    {
        Cfg c;
        c.stereoMode = static_cast<float> (stereoMode);
        INFO ("stereo mode " << stereoMode);

        SECTION ("identical (mono) input: both channels agree and the tone is cut")
        {
            auto fx = makeFx (c);
            const size_t lat = static_cast<size_t> (fx->latencySamples());
            const Stereo in = dualMono (m);
            const auto out = processed (*fx, in);
            float worst = 0.0f;
            for (size_t i = 0; i < n; ++i)
                worst = std::max (worst, std::fabs (out.l[i] - out.r[i]));
            CHECK (worst < 1.0e-6f);
            CHECK (gainAt (in.l, out.l, f, sr, lat, begin, 0.5) <= -3.0);
        }

        SECTION ("anti-phase input stays anti-phase and is cut, not cancelled")
        {
            auto fx = makeFx (c);
            const size_t lat = static_cast<size_t> (fx->latencySamples());
            Stereo in { m, m };
            for (auto& x : in.r)
                x = -x;
            const auto out = processed (*fx, in);
            float worst = 0.0f;
            for (size_t i = 0; i < n; ++i)
                worst = std::max (worst, std::fabs (out.l[i] + out.r[i]));
            CHECK (worst < 1.0e-6f);
            CHECK (gainAt (in.l, out.l, f, sr, lat, begin, 0.5) <= -3.0);
            CHECK (peakOf (out.l, begin) > 0.05f);
        }
    }

    SECTION ("L-only and R-only input: the silent side stays silent, the live side is treated")
    {
        Cfg c;   // L/R, Link 100
        for (const int side : { 0, 1 })
        {
            INFO ("live side " << side);
            auto fx = makeFx (c);
            const size_t lat = static_cast<size_t> (fx->latencySamples());
            Stereo in { m, std::vector<float> (n, 0.0f) };
            if (side == 1)
                std::swap (in.l, in.r);
            const auto out = processed (*fx, in);
            const auto& live = side == 0 ? out.l : out.r;
            const auto& silent = side == 0 ? out.r : out.l;
            CHECK (peakOf (silent) < 1.0e-6f);
            CHECK (gainAt (side == 0 ? in.l : in.r, live, f, sr, lat, begin, 0.5) <= -2.0);
        }
    }
}

TEST_CASE ("Mr. Soother T04 Link 100 agrees on both channels and Link 0 leaves a clean channel clean", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (1.8, sr);
    const double f = 3150.0;
    const size_t begin = secondsToSamples (1.2, sr);
    // L carries a prominent partial over its pink bed, R is a different pink bed with no partial at all.
    Stereo in { pinkWithTone (n, sr, f, 121u).l, pinkNoise (n, 122u, 0.05) };

    SECTION ("Link 100: one shared reduction, so the clean channel is treated like the other")
    {
        Cfg c;
        auto fx = makeFx (c);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto out = processed (*fx, in);
        const double gl = gainAt (in.l, out.l, f, sr, lat, begin, 0.5);
        const double gr = gainAt (in.r, out.r, f, sr, lat, begin, 0.5);
        INFO ("L " << gl << " dB, R " << gr << " dB");
        CHECK (gl <= -3.0);
        CHECK (gr == Approx (gl).margin (0.5));
    }

    SECTION ("Link 0: the clean channel is bit-identical to processing it alone")
    {
        Cfg c;
        c.link = 0.0f;
        auto fx = makeFx (c);
        auto solo = makeFx (c);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto out = processed (*fx, in);
        Stereo alone { std::vector<float> (n, 0.0f), in.r };
        const auto outAlone = processed (*solo, alone);
        float worst = 0.0f;
        for (size_t i = 0; i < n; ++i)
            worst = std::max (worst, std::fabs (out.r[i] - outAlone.r[i]));
        INFO ("difference " << toDb (worst) << " dBFS");
        CHECK (worst < 1.0e-6f);
        CHECK (gainAt (in.l, out.l, f, sr, lat, begin, 0.5) <= -3.0);
        CHECK (gainAt (in.r, out.r, f, sr, lat, begin, 0.5) >= -0.5);
    }

    SECTION ("uncorrelated channels with different partials: independent at Link 0, shared at Link 100")
    {
        Stereo two { pinkWithTone (n, sr, 3150.0, 131u).l, pinkWithTone (n, sr, 5200.0, 132u).l };
        for (const float link : { 0.0f, 100.0f })
        {
            INFO ("link " << link);
            Cfg c;
            c.link = link;
            auto fx = makeFx (c);
            const size_t lat = static_cast<size_t> (fx->latencySamples());
            const auto out = processed (*fx, two);
            REQUIRE (allFinite (out.l));
            const double l3 = gainAt (two.l, out.l, 3150.0, sr, lat, begin, 0.5), l5 = gainAt (two.l, out.l, 5200.0, sr, lat, begin, 0.5);
            const double r3 = gainAt (two.r, out.r, 3150.0, sr, lat, begin, 0.5), r5 = gainAt (two.r, out.r, 5200.0, sr, lat, begin, 0.5);
            INFO ("L: 3150 " << l3 << " 5200 " << l5 << "   R: 3150 " << r3 << " 5200 " << r5);
            CHECK (l3 <= -3.0);
            CHECK (r5 <= -3.0);
            if (link == 0.0f)
            {
                CHECK (l5 >= -1.0);   // the other channel's partial does not reach this channel
                CHECK (r3 >= -1.0);
            }
            else
            {
                CHECK (l5 <= -1.5);   // the shared detector treats both partials on both channels
                CHECK (r3 <= -1.5);
            }
        }
    }

    SECTION ("a centred voice with uncorrelated hiss is treated equally on both channels at any Link")
    {
        Stereo voice { pinkNoise (n, 141u, 0.01), pinkNoise (n, 142u, 0.01) };
        for (int h = 1; h <= 12; ++h)
        {
            const auto partial = sineVec (n, 220.0 * h, 0.12 / h, sr);
            addInto (voice.l, partial);
            addInto (voice.r, partial);
        }
        for (const float link : { 0.0f, 100.0f })
        {
            INFO ("link " << link);
            Cfg c;
            c.link = link; c.lowHz = 150.0f; c.highHz = 6000.0f;
            auto fx = makeFx (c);
            const auto out = processed (*fx, voice);
            REQUIRE (allFinite (out.l));
            const size_t lat = static_cast<size_t> (fx->latencySamples());
            const double gl = gainAt (voice.l, out.l, 1320.0, sr, lat, begin, 0.5), gr = gainAt (voice.r, out.r, 1320.0, sr, lat, begin, 0.5);
            CHECK (std::fabs (gl - gr) < 1.0);
            CHECK (gl <= 0.05);
            CHECK (gr <= 0.05);
        }
    }
}

TEST_CASE ("Mr. Soother T04 R06 leaves a pure Side untouched and ducks the Mid; M04 leaves a pure Mid untouched", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (1.8, sr);
    const size_t begin = secondsToSamples (1.2, sr);
    auto tonesOver = [&] (std::uint32_t seed)
    {
        auto v = pinkNoise (n, seed, 0.05);
        addInto (v, sineVec (n, 1150.0, 0.08, sr));
        addInto (v, sineVec (n, 2600.0, 0.06, sr, 0.5));
        return v;
    };
    auto negate = [] (std::vector<float> v)
    {
        for (auto& x : v)
            x = -x;
        return v;
    };
    // A loud, mono lead as the key.
    Stereo key = dualMono (sineVec (n, 1150.0, 0.4, sr));
    addInto (key.l, sineVec (n, 2600.0, 0.3, sr));
    key.r = key.l;

    SECTION ("R06 as shipped: a pure Side program with a loud key passes unchanged")
    {
        auto fx = makeFx (48000.0);
        loadPreset (*fx, "R06");
        commit (*fx);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto side = tonesOver (151u);
        const Stereo in { side, negate (side) };
        const auto out = processed (*fx, in, 512, &key);
        REQUIRE (allFinite (out.l));
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::connectedActive);
        const float dl = maxDiff (out.l, in.l, lat, secondsToSamples (0.1, sr), n - lat - 1);
        const float dr = maxDiff (out.r, in.r, lat, secondsToSamples (0.1, sr), n - lat - 1);
        INFO ("pure Side residual " << toDb (std::max (dl, dr)) << " dBFS");
        CHECK (dl < kNull100);
        CHECK (dr < kNull100);
    }

    SECTION ("R06 at full strength: the Mid is ducked where the key is, the Side of a mixed program is still untouched")
    {
        auto fx = makeFx (48000.0);
        loadPreset (*fx, "R06");
        fx->setParam (soo::depthIndex, 100.0f);
        fx->setParam (soo::maxCutDbIndex, 12.0f);
        commit (*fx);
        const size_t lat = static_cast<size_t> (fx->latencySamples());

        // Mid-only program: ducked at the key's partials, not at a protected frequency.
        const auto mid = tonesOver (152u);
        const Stereo inMid = dualMono (mid);
        const auto outMid = processed (*fx, inMid, 512, &key);
        const double duck1150 = gainAt (inMid.l, outMid.l, 1150.0, sr, lat, begin, 0.5);
        const double duck2600 = gainAt (inMid.l, outMid.l, 2600.0, sr, lat, begin, 0.5);
        INFO ("Mid at 1150 Hz " << duck1150 << " dB, 2600 Hz " << duck2600 << " dB");
        CHECK (duck1150 <= -1.0);
        CHECK (duck2600 <= -1.0);
        CHECK (peakOf (outMid.l) > 0.05f);

        // Mixed program (independent beds, so Mid and Side both carry energy): the Side channel is bit-for-bit what went in.
        fx->reset();
        const Stereo mixedIn { tonesOver (153u), tonesOver (154u) };
        const auto mixedOut = processed (*fx, mixedIn, 512, &key);
        const float inv = static_cast<float> (1.0 / std::sqrt (2.0));
        float worstSide = 0.0f, midChange = 0.0f;
        for (size_t i = secondsToSamples (0.1, sr); i + lat < n; ++i)
        {
            const float sIn = (mixedIn.l[i] - mixedIn.r[i]) * inv, sOut = (mixedOut.l[i + lat] - mixedOut.r[i + lat]) * inv;
            const float mIn = (mixedIn.l[i] + mixedIn.r[i]) * inv, mOut = (mixedOut.l[i + lat] + mixedOut.r[i + lat]) * inv;
            worstSide = std::max (worstSide, std::fabs (sOut - sIn));
            midChange = std::max (midChange, std::fabs (mOut - mIn));
        }
        INFO ("Side residual " << toDb (worstSide) << " dBFS");
        CHECK (worstSide < kNull100);
        CHECK (midChange > 1.0e-3f);   // the Mid really was treated
    }

    SECTION ("M04 as shipped: a pure Mid program passes unchanged")
    {
        auto fx = makeFx (48000.0);
        loadPreset (*fx, "M04");
        commit (*fx);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        CHECK (lat == 1024);
        const Stereo in = dualMono (tonesOver (161u));
        const auto out = processed (*fx, in);
        REQUIRE (allFinite (out.l));
        const float dl = maxDiff (out.l, in.l, lat, secondsToSamples (0.1, sr), n - lat - 1);
        const float dr = maxDiff (out.r, in.r, lat, secondsToSamples (0.1, sr), n - lat - 1);
        INFO ("pure Mid residual " << toDb (std::max (dl, dr)) << " dBFS");
        CHECK (dl < kNull100);
        CHECK (dr < kNull100);
    }

    SECTION ("M04 at full strength: the Side is cut, the Mid of a mixed program is untouched")
    {
        auto fx = makeFx (48000.0);
        loadPreset (*fx, "M04");
        fx->setParam (soo::depthIndex, 100.0f);
        fx->setParam (soo::maxCutDbIndex, 12.0f);
        fx->setParam (soo::mixIndex, 100.0f);
        commit (*fx);
        const size_t lat = static_cast<size_t> (fx->latencySamples());

        auto sideTone = pinkNoise (n, 162u, 0.05);
        addInto (sideTone, sineVec (n, 3210.0, toneAmpAbovePink (0.05, 12.0), sr));
        const Stereo inSide { sideTone, negate (sideTone) };
        const auto outSide = processed (*fx, inSide);
        const double cut = gainAt (inSide.l, outSide.l, 3210.0, sr, lat, begin, 0.5);
        INFO ("Side partial " << cut << " dB");
        CHECK (cut <= -2.0);

        fx->reset();
        const Stereo mixedIn { tonesOver (163u), tonesOver (164u) };
        const auto mixedOut = processed (*fx, mixedIn);
        const float inv = static_cast<float> (1.0 / std::sqrt (2.0));
        float worstMid = 0.0f, sideChange = 0.0f;
        for (size_t i = secondsToSamples (0.1, sr); i + lat < n; ++i)
        {
            const float sIn = (mixedIn.l[i] - mixedIn.r[i]) * inv, sOut = (mixedOut.l[i + lat] - mixedOut.r[i + lat]) * inv;
            const float mIn = (mixedIn.l[i] + mixedIn.r[i]) * inv, mOut = (mixedOut.l[i + lat] + mixedOut.r[i + lat]) * inv;
            worstMid = std::max (worstMid, std::fabs (mOut - mIn));
            sideChange = std::max (sideChange, std::fabs (sOut - sIn));
        }
        INFO ("Mid residual " << toDb (worstMid) << " dBFS");
        CHECK (worstMid < kNull100);
        CHECK (sideChange > 1.0e-3f);
    }
}

// =================================================================================================
// T05: side-chain
// =================================================================================================
namespace
{
    /** Mono lead-like key: two steady partials. */
    Stereo keyPartials (size_t n, double sr, double amp = 0.4)
    {
        auto v = sineVec (n, 1150.0, amp, sr);
        addInto (v, sineVec (n, 2600.0, amp * 0.75, sr, 0.5));
        return dualMono (v);
    }

    /** Like run(), but the key is connected only for the first `keySamples` samples and disconnected (null) afterwards. */
    void runKeyedUntil (Effect& fx, Stereo& io, const Stereo& key, size_t keySamples, int block = 512)
    {
        const int n = static_cast<int> (io.size());
        for (int pos = 0; pos < n; pos += block)
        {
            const int len = std::min (block, n - pos);
            const auto p = static_cast<size_t> (pos);
            const bool connected = p < keySamples;
            fx.process (io.l.data() + pos, io.r.data() + pos, len,
                        connected ? key.l.data() + p : nullptr, connected ? key.r.data() + p : nullptr, 120.0);
        }
    }

    Cfg duckCfg()
    {
        Cfg c;
        c.keyMode = 1.0f; c.mode = 1.0f; c.depth = 100.0f; c.detail = 40.0f; c.maxCutDb = 12.0f;
        c.attackMs = 5.0f; c.releaseMs = 100.0f; c.lowHz = 200.0f; c.highHz = 8000.0f;
        return c;
    }
}

TEST_CASE ("Mr. Soother T05 a missing external key never self-keys and relaxes to unity", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (2.0, sr);
    const auto in = pinkWithTone (n, sr, 3150.0, 201u, 0.05, 24.0);   // a program that WOULD be cut if it keyed itself
    const size_t begin = secondsToSamples (1.2, sr);

    SECTION ("sanity: the same program is cut when the key is Internal")
    {
        Cfg c = duckCfg();
        c.keyMode = 0.0f;
        auto fx = makeFx (c);
        const auto out = processed (*fx, in);
        CHECK (gainAt (in.l, out.l, 3150.0, sr, static_cast<size_t> (fx->latencySamples()), begin, 0.5) <= -3.0);
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::internal);
    }

    SECTION ("External with null pointers: Missing, unity, and the latency does not move")
    {
        auto fx = makeFx (duckCfg());
        const int lat = fx->latencySamples();
        const auto out = processed (*fx, in);
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::missing);
        CHECK (fx->latencySamples() == lat);
        CHECK (soo::readTelemetry (*fx).latencySamples == lat);
        CHECK (maxDiff (out.l, in.l, static_cast<size_t> (lat), 0, n - static_cast<size_t> (lat) - 1) < kNull100);
        CHECK (maxDiff (out.r, in.r, static_cast<size_t> (lat), 0, n - static_cast<size_t> (lat) - 1) < kNull100);
        CHECK (soo::readTelemetry (*fx).deepestCutDb < 0.01f);
    }

    SECTION ("a key that is the program's own buffer is treated as Missing")
    {
        auto fx = makeFx (duckCfg());
        const int lat = fx->latencySamples();
        Stereo io = in;
        for (size_t pos = 0; pos < n; pos += 512)
        {
            const int len = static_cast<int> (std::min<size_t> (512, n - pos));
            fx->process (io.l.data() + pos, io.r.data() + pos, len, io.l.data() + pos, io.r.data() + pos, 120.0);
        }
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::missing);
        CHECK (maxDiff (io.l, in.l, static_cast<size_t> (lat), 0, n - static_cast<size_t> (lat) - 1) < kNull100);
    }

    SECTION ("dropping a connected key relaxes the reduction smoothly to unity with a stable latency")
    {
        const size_t total = secondsToSamples (3.0, sr), keyEnd = secondsToSamples (1.2, sr);
        Stereo prog = dualMono (pinkNoise (total, 202u, 0.05));
        const auto key = keyPartials (total, sr);
        auto fx = makeFx (duckCfg());
        const int lat = fx->latencySamples();
        auto io = prog;
        runKeyedUntil (*fx, io, key, keyEnd);
        CHECK (fx->latencySamples() == lat);
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::missing);

        const size_t win = secondsToSamples (0.05, sr);
        const auto g = gainTrajectory (prog.l, io.l, 1150.0, 3.0, sr, static_cast<size_t> (lat), win);
        const size_t dropWindow = keyEnd / win;
        INFO ("ducked by the key: " << g[dropWindow - 3] << " dB");
        CHECK (g[dropWindow - 3] <= -1.5);
        for (size_t k = dropWindow + 1; k + 1 < g.size(); ++k)
        {
            INFO ("window " << k);
            CHECK (std::fabs (g[k + 1] - g[k]) <= 3.5);
            CHECK (g[k + 1] >= g[k] - 1.0);
        }
        CHECK (meanOf (g, dropWindow + 14, g.size() - 1) >= -0.5);   // unity within 0.7 s
    }
}

TEST_CASE ("Mr. Soother T05 connected silent keys, silent programs and Key Listen", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (1.5, sr);
    const auto loud = pinkWithTone (n, sr, 3150.0, 211u, 0.05, 24.0);

    SECTION ("a connected but silent key is its own state and does not cut")
    {
        auto fx = makeFx (duckCfg());
        const int lat = fx->latencySamples();
        const Stereo silentKey { std::vector<float> (n, 0.0f), std::vector<float> (n, 0.0f) };
        const auto out = processed (*fx, loud, 512, &silentKey);
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::connectedSilent);
        CHECK (maxDiff (out.l, loud.l, static_cast<size_t> (lat), 0, n - static_cast<size_t> (lat) - 1) < kNull100);
        CHECK (soo::readTelemetry (*fx).deepestCutDb < 0.01f);
    }

    SECTION ("a silent program with a loud key stays silent; Key Listen plays the key, Normal never does")
    {
        const Stereo silence { std::vector<float> (n, 0.0f), std::vector<float> (n, 0.0f) };
        const auto key = keyPartials (n, sr, 0.5);
        auto fx = makeFx (duckCfg());
        const auto out = processed (*fx, silence, 512, &key);
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::connectedActive);
        CHECK (peakOf (out.l) < 1.0e-6f);
        CHECK (peakOf (out.r) < 1.0e-6f);

        fx->reset();
        soo::setAuditionMode (*fx, soo::AuditionMode::keyListen);
        const auto listened = processed (*fx, silence, 512, &key);
        REQUIRE (allFinite (listened.l));
        CHECK (soo::readTelemetry (*fx).activeAudition == soo::AuditionMode::keyListen);
        CHECK (peakOf (listened.l, secondsToSamples (0.5, sr)) > 0.05f);
    }

    SECTION ("Key Listen is refused while the key is missing: the output stays the dry program")
    {
        auto fx = makeFx (duckCfg());
        const int lat = fx->latencySamples();
        soo::setAuditionMode (*fx, soo::AuditionMode::keyListen);
        const auto out = processed (*fx, loud);
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::missing);
        CHECK (soo::readTelemetry (*fx).activeAudition != soo::AuditionMode::keyListen);
        CHECK (maxDiff (out.l, loud.l, static_cast<size_t> (lat), secondsToSamples (0.3, sr), n - static_cast<size_t> (lat) - 1) < kNull100);
    }
}

TEST_CASE ("Mr. Soother T05 stereo and mono keys duck only where the key is, and the cut applies to the program only", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (1.8, sr);
    const size_t begin = secondsToSamples (1.2, sr);
    const Stereo prog = dualMono (pinkNoise (n, 221u, 0.05));

    struct KeyCase { const char* name; Stereo key; };
    Stereo stereoKey { sineVec (n, 1150.0, 0.4, sr), sineVec (n, 1150.0, 0.4, sr, 1.9) };
    addInto (stereoKey.l, sineVec (n, 2600.0, 0.3, sr));
    addInto (stereoKey.r, sineVec (n, 2600.0, 0.3, sr, 2.3));
    Stereo leftOnly { keyPartials (n, sr).l, std::vector<float> (n, 0.0f) };
    const KeyCase cases[] { { "mono", keyPartials (n, sr) }, { "stereo", stereoKey }, { "left only", leftOnly } };

    for (const auto& kc : cases)
    {
        INFO (kc.name << " key");
        auto fx = makeFx (duckCfg());
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto out = processed (*fx, prog, 512, &kc.key);
        REQUIRE (allFinite (out.l));
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::connectedActive);
        const double d1150 = gainAt (prog.l, out.l, 1150.0, sr, lat, begin, 0.5);
        const double d2600 = gainAt (prog.l, out.l, 2600.0, sr, lat, begin, 0.5);
        const double protectedBand = gainAt (prog.l, out.l, 5200.0, sr, lat, begin, 0.5);
        const double belowWindow = gainAt (prog.l, out.l, 100.0, sr, lat, begin, 0.5);
        INFO ("1150 Hz " << d1150 << " dB, 2600 Hz " << d2600 << " dB, 5200 Hz " << protectedBand << " dB, 100 Hz " << belowWindow << " dB");
        CHECK (d1150 <= -1.5);
        CHECK (d2600 <= -1.0);
        CHECK (protectedBand >= -0.5);   // protected frequency
        CHECK (belowWindow >= -0.5);     // outside the detector window
        // The key never leaks into the output: its partials are not added to the program.
        const auto keyInOut = std::abs (project (out.l, 1150.0, sr, begin + lat, cycleWindow (1150.0, sr, 0.5)));
        const auto keyInProg = std::abs (project (prog.l, 1150.0, sr, begin, cycleWindow (1150.0, sr, 0.5)));
        CHECK (keyInOut <= keyInProg * 1.01);
    }
}

TEST_CASE ("Mr. Soother T05 R06 and R08 duck on the key and recover", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;

    SECTION ("R06 Space for lead: the Mid makes room while the lead sings and returns when it stops")
    {
        const size_t n = secondsToSamples (3.0, sr), keyEnd = secondsToSamples (1.4, sr);
        const Stereo prog = dualMono (pinkNoise (n, 231u, 0.05));
        auto key = keyPartials (n, sr, 0.5);
        for (size_t i = keyEnd; i < n; ++i)
            key.l[i] = key.r[i] = 0.0f;
        auto fx = makeFx (48000.0);
        loadPreset (*fx, "R06");
        fx->setParam (soo::depthIndex, 100.0f);   // full strength so the measurement is clear; the key type, focus and window stay as shipped
        fx->setParam (soo::maxCutDbIndex, 12.0f);
        commit (*fx);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto out = processed (*fx, prog, 512, &key);
        REQUIRE (allFinite (out.l));
        const size_t win = secondsToSamples (0.05, sr);
        const auto g = gainTrajectory (prog.l, out.l, 1150.0, 3.0, sr, lat, win);
        const size_t endWin = keyEnd / win;
        INFO ("ducked " << g[endWin - 3] << " dB, recovered " << meanOf (g, g.size() - 6, g.size() - 1) << " dB");
        CHECK (g[endWin - 3] <= -1.0);
        CHECK (meanOf (g, g.size() - 6, g.size() - 1) >= -0.5);
        CHECK (soo::readTelemetry (*fx).keyStatus == soo::KeyStatus::connectedSilent);   // the lead has stopped
    }

    SECTION ("R08 Kick pocket: the low end ducks on the kick, the top of the synth stays put, and the release recovers")
    {
        const size_t n = secondsToSamples (3.2, sr);
        Stereo prog = dualMono (sineVec (n, 68.0, 0.3, sr));
        addInto (prog.l, sineVec (n, 125.0, 0.2, sr, 0.4));
        addInto (prog.l, sineVec (n, 2000.0, 0.1, sr, 1.1));
        addInto (prog.l, pinkNoise (n, 232u, 0.01));
        prog.r = prog.l;
        Stereo key { std::vector<float> (n, 0.0f), std::vector<float> (n, 0.0f) };
        for (const double hit : { 0.3, 2.0 })
        {
            const size_t start = secondsToSamples (hit, sr), len = secondsToSamples (0.15, sr);   // a 150 ms kick that ends exactly
            for (size_t i = 0; i < len && start + i < n; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const double env = 0.5 - 0.5 * std::cos (kPi * static_cast<double> (len - i) / static_cast<double> (len));
                key.l[start + i] = static_cast<float> (0.8 * env * std::sin (2.0 * kPi * 60.0 * t));
            }
        }
        key.r = key.l;

        auto fx = makeFx (48000.0);
        loadPreset (*fx, "R08");   // as shipped: External, Hard, 32 to 240 Hz, 6 dB cap, release 205 ms
        commit (*fx);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto out = processed (*fx, prog, 512, &key);
        REQUIRE (allFinite (out.l));

        const size_t win = secondsToSamples (0.02, sr);
        const auto low = gainTrajectory (prog.l, out.l, 68.0, 2.0, sr, lat, win);
        const auto top = gainTrajectory (prog.l, out.l, 2000.0, 4.0, sr, lat, win);
        const double duck1 = minOf (low, secondsToSamples (0.3, sr) / win, secondsToSamples (0.55, sr) / win);
        const double duck2 = minOf (low, secondsToSamples (2.0, sr) / win, secondsToSamples (2.25, sr) / win);
        const double settled = meanOf (low, secondsToSamples (1.45, sr) / win, secondsToSamples (1.7, sr) / win);
        INFO ("duck " << duck1 << " / " << duck2 << " dB, recovered " << settled << " dB, top min " << minOf (top, 10, top.size() - 5) << " dB");
        CHECK (duck1 <= -1.5);
        CHECK (duck2 <= -1.5);
        CHECK (settled >= -1.0);   // 1.0 to 1.25 s after the kick ended, with a 205 ms release
        CHECK (minOf (top, 10, top.size() - 5) >= -0.5);   // the top of the synth is not ducked
        CHECK (soo::readTelemetry (*fx).deepestCutDb <= 6.1f);
    }
}

TEST_CASE ("Mr. Soother T05 auditions clear on reset, prepare, loadState and bypass and are never saved", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    auto fx = makeFx (Cfg {});
    const std::string savedBefore = fx->saveState();

    auto arm = [&] (soo::AuditionMode mode)
    {
        soo::setAuditionMode (*fx, mode);
        soo::setListenBand (*fx, 3);
        CHECK (soo::auditionMode (*fx) == mode);
        CHECK (soo::listenBand (*fx) == 3);
    };

    for (const auto mode : { soo::AuditionMode::delta, soo::AuditionMode::keyListen, soo::AuditionMode::bandListen })
    {
        arm (mode);
        CHECK (fx->saveState() == savedBefore);   // an audition is never part of the saved state
        fx->reset();
        CHECK (soo::auditionMode (*fx) == soo::AuditionMode::normal);

        arm (mode);
        fx->prepare (sr, 512);
        CHECK (soo::auditionMode (*fx) == soo::AuditionMode::normal);

        arm (mode);
        fx->loadState (fx->saveState());
        CHECK (soo::auditionMode (*fx) == soo::AuditionMode::normal);

        arm (mode);
        soo::setBypass (*fx, true);
        CHECK (soo::auditionMode (*fx) == soo::AuditionMode::normal);
        soo::setBypass (*fx, false);
    }

    // The audible effect of each audition, and that clearing it restores the normal output.
    const size_t n = secondsToSamples (1.0, sr);
    const auto in = pinkWithTone (n, sr, 3150.0, 241u, 0.05, 24.0);
    Cfg c;
    c.depth = 100.0f; c.maxCutDb = 12.0f;
    auto a = makeFx (c);
    setBand (*a, 0, soo::Shape::bell, 3150.0f, 6.0f, 2.0f);
    commit (*a);
    const int lat = a->latencySamples();
    const auto normal = processed (*a, in);

    a->reset();
    soo::setAuditionMode (*a, soo::AuditionMode::delta);
    const auto delta = processed (*a, in);
    CHECK (soo::readTelemetry (*a).activeAudition == soo::AuditionMode::delta);
    // Delta is what the effect removed: smaller than the program, and not silent.
    CHECK (rmsOf (delta.l, secondsToSamples (0.5, sr), n) > 1.0e-3);
    CHECK (rmsOf (delta.l, secondsToSamples (0.5, sr), n) < rmsOf (in.l, secondsToSamples (0.5, sr), n));

    a->reset();
    soo::setAuditionMode (*a, soo::AuditionMode::bandListen);
    soo::setListenBand (*a, 0);
    const auto band = processed (*a, in);
    REQUIRE (allFinite (band.l));
    CHECK (soo::readTelemetry (*a).activeAudition == soo::AuditionMode::bandListen);
    CHECK (maxDiff (band.l, normal.l, 0, secondsToSamples (0.5, sr), n) > 1.0e-3f);

    a->reset();   // audition cleared: the effect plays normally again
    const auto again = processed (*a, in);
    CHECK (soo::readTelemetry (*a).activeAudition == soo::AuditionMode::normal);
    CHECK (maxDiff (again.l, normal.l, 0, 0, n) < 1.0e-6f);
    (void) lat;

    // Delta of a zero-Depth effect is silence: nothing was removed.
    Cfg off;
    off.depth = 0.0f;
    auto z = makeFx (off);
    soo::setAuditionMode (*z, soo::AuditionMode::delta);
    const auto zero = processed (*z, in);
    CHECK (peakOf (zero.l, secondsToSamples (0.3, sr)) < kNull100);
}

// =================================================================================================
// T06: limits and timing
// =================================================================================================
TEST_CASE ("Mr. Soother T06 randomized parameter sweeps stay finite, never louder than the input, and under the cap", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (0.45, sr);
    const auto in = program (n, sr, 301u);
    const auto key = keyPartials (n, sr, 0.3);
    const auto& specs = paramSpecs (EffectType::mrSoother);
    Lcg g (777u);
    auto uniform = [&] (float lo, float hi) { return lo + (hi - lo) * static_cast<float> (0.5 * (g.next() + 1.0)); };

    for (int trial = 0; trial < 90; ++trial)
    {
        auto fx = makeFx (sr);
        for (int i = 0; i < soo::globalParamCount; ++i)
            fx->setParam (i, uniform (specs[static_cast<size_t> (i)].min, specs[static_cast<size_t> (i)].max));
        for (int b = 0; b < soo::bandCount; ++b)
            for (int o = 0; o < soo::paramsPerBand; ++o)
            {
                const int i = soo::bandParam (b, o);
                fx->setParam (i, uniform (specs[static_cast<size_t> (i)].min, specs[static_cast<size_t> (i)].max));
            }
        fx->setParam (soo::wetTrimDbIndex, 0.0f);
        fx->setParam (soo::outDbIndex, 0.0f);
        // Half the trials sweep the extremes of Depth, Detail, Link and Mix explicitly.
        if (trial % 2 == 0)
        {
            fx->setParam (soo::depthIndex, trial % 4 == 0 ? 100.0f : 0.0f);
            fx->setParam (soo::detailIndex, trial % 8 == 0 ? 100.0f : 0.0f);
            fx->setParam (soo::linkIndex, trial % 6 == 0 ? 0.0f : 100.0f);
            fx->setParam (soo::mixIndex, trial % 10 == 0 ? 0.0f : 100.0f);
        }
        const float cap = fx->param (soo::maxCutDbIndex);
        const bool tracking = fx->param (soo::lowLatencyIndex) > 0.5f;
        commit (*fx);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        INFO ("trial " << trial << ": depth " << fx->param (soo::depthIndex) << " detail " << fx->param (soo::detailIndex)
                       << " low " << fx->param (soo::lowHzIndex) << " high " << fx->param (soo::highHzIndex)
                       << " cap " << cap << " tracking " << tracking);
        const bool external = fx->param (soo::keyModeIndex) > 0.5f;
        const auto out = processed (*fx, in, 512, external ? &key : nullptr);
        REQUIRE (allFinite (out.l));
        REQUIRE (allFinite (out.r));

        const auto tel = soo::readTelemetry (*fx);
        CHECK (tel.deepestCutDb >= 0.0f);
        if (cap > 0.0f)
            CHECK (tel.deepestCutDb <= std::max (cap, soo::maxCutFloorDb) + 0.1f);
        else
            CHECK (tel.deepestCutDb < 60.0f);   // Off keeps a finite safety floor

        std::vector<float> aL (out.l.begin() + static_cast<long> (lat), out.l.end()), aR (out.r.begin() + static_cast<long> (lat), out.r.end());
        const size_t from = secondsToSamples (0.1, sr), to = n - lat;
        const double inE = rmsOf (in.l, from, to) + rmsOf (in.r, from, to), outE = rmsOf (aL, from, to) + rmsOf (aR, from, to);
        CHECK (outE <= inE * 1.03);
    }
}

TEST_CASE ("Mr. Soother T06 the maximum cut holds within 0.1 dB, also when automated downward", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    // A dominant tone over a very quiet bed: the cut reaches its limit and can be read off precisely.
    auto dominant = [&] (size_t n)
    {
        Stereo s = dualMono (pinkNoise (n, 311u, 0.003));
        const auto tone = sineVec (n, 3000.0, 0.3, sr);
        addInto (s.l, tone);
        addInto (s.r, tone);
        return s;
    };

    for (const float cap : { 1.0f, 3.0f, 6.0f, 12.0f })
    {
        INFO ("cap " << cap << " dB");
        Cfg c;
        c.depth = 100.0f; c.detail = 50.0f; c.maxCutDb = cap;
        auto fx = makeFx (c);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto in = dominant (secondsToSamples (1.6, sr));
        const auto out = processed (*fx, in);
        const double gain = gainAt (in.l, out.l, 3000.0, sr, lat, secondsToSamples (1.0, sr), 0.5);
        INFO ("measured " << gain << " dB, telemetry " << soo::readTelemetry (*fx).deepestCutDb << " dB");
        CHECK (gain >= -(cap + 0.1));
        CHECK (gain <= -0.5 * cap);   // the limit is really reached, so the bound is not vacuous
        CHECK (soo::readTelemetry (*fx).deepestCutDb <= cap + 0.1f);
        CHECK (fx->gainReductionDb() >= -(cap + 0.1f));
    }

    SECTION ("lowering the cap while it is working: the new limit holds as soon as it is smoothed")
    {
        Cfg c;
        c.depth = 100.0f; c.detail = 50.0f; c.maxCutDb = 12.0f;
        auto fx = makeFx (c);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const size_t total = secondsToSamples (2.6, sr), change = secondsToSamples (1.4, sr);
        const auto in = dominant (total);
        Stereo out = in;
        Stereo first { std::vector<float> (in.l.begin(), in.l.begin() + static_cast<long> (change)), std::vector<float> (in.r.begin(), in.r.begin() + static_cast<long> (change)) };
        run (*fx, first);
        const float deepBefore = soo::readTelemetry (*fx).deepestCutDb;
        CHECK (deepBefore > 6.0f);   // a deep cut was in place

        fx->setParam (soo::maxCutDbIndex, 3.0f);    // automated downward
        Stereo second { std::vector<float> (in.l.begin() + static_cast<long> (change), in.l.end()), std::vector<float> (in.r.begin() + static_cast<long> (change), in.r.end()) };
        // Look at the telemetry a few hops after the change, block by block.
        const size_t step = 256;
        float worstAfter = 0.0f;
        for (size_t pos = 0; pos < second.size(); pos += step)
        {
            const int len = static_cast<int> (std::min (step, second.size() - pos));
            fx->process (second.l.data() + pos, second.r.data() + pos, len, nullptr, nullptr, 120.0);
            if (pos >= 8 * step)   // two frames after the change, the cap is in force
                worstAfter = std::max (worstAfter, soo::readTelemetry (*fx).deepestCutDb);
        }
        INFO ("deepest cut after the change " << worstAfter << " dB");
        CHECK (worstAfter <= 3.1f);

        for (size_t i = 0; i < change; ++i) { out.l[i] = first.l[i]; out.r[i] = first.r[i]; }
        for (size_t i = 0; i < second.size(); ++i) { out.l[change + i] = second.l[i]; out.r[change + i] = second.r[i]; }
        const double settled = gainAt (in.l, out.l, 3000.0, sr, lat, total - secondsToSamples (0.6, sr) - lat, 0.5);
        INFO ("settled gain " << settled << " dB");
        CHECK (settled >= -3.1);
        CHECK (settled <= -1.5);
    }
}

TEST_CASE ("Mr. Soother T06 attack and release behave the same across sample rates and block sizes", "[dsp][mrSoother][soother]")
{
    struct Timing { double attackMs, releaseMs, finalCut; };
    // A partial 6 dB over the bed asks for a cut well inside the 12 dB cap, so the cut follows the time laws instead of
    // being pinned by the cap. The partial sits on the centre of an analysis bin at every rate, so the final cut is the same.
    auto measure = [&] (double sr, int block)
    {
        const double binHz = sr / static_cast<double> (soo::frameSizeFor (sr));
        const double f = std::round (3000.0 / binHz) * binHz;
        Cfg c;
        c.depth = 100.0f; c.detail = 50.0f; c.maxCutDb = 12.0f; c.attackMs = 40.0f; c.releaseMs = 300.0f;
        auto fx = makeFx (c, sr, block);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const size_t n = secondsToSamples (3.2, sr), on = secondsToSamples (0.5, sr), off = secondsToSamples (1.7, sr);
        Stereo in = dualMono (pinkNoise (n, 321u, 0.05));
        addInto (in.l, sineVec (off - on, f, toneAmpAbovePink (0.05, 6.0), sr), on);
        in.r = in.l;
        const auto out = processed (*fx, in, block);
        const size_t win = secondsToSamples (0.005, sr);
        const auto raw = gainTrajectory (in.l, out.l, f, 10.0, sr, lat, win);
        std::vector<double> g (raw.size());   // three-window smoothing
        for (size_t k = 0; k < raw.size(); ++k)
            g[k] = (raw[k > 0 ? k - 1 : k] + raw[k] + raw[k + 1 < raw.size() ? k + 1 : k]) / 3.0;
        const size_t kOn = on / win, kOff = off / win;
        const double finalCut = -meanOf (g, kOff - 40, kOff - 10);
        Timing t { 0.0, 0.0, finalCut };
        for (size_t k = kOn; k < kOff; ++k)
            if (g[k] <= -0.63 * finalCut) { t.attackMs = static_cast<double> (k - kOn) * 5.0; break; }
        for (size_t k = kOff + 8; k < g.size(); ++k)   // skip the window that still holds the last cycles of the partial
            if (g[k] >= -0.37 * finalCut) { t.releaseMs = static_cast<double> (k - kOff) * 5.0; break; }
        return t;
    };

    const auto ref = measure (48000.0, 512);
    INFO ("48 kHz: final cut " << ref.finalCut << " dB, attack (63 %) " << ref.attackMs << " ms, release (to 37 %) " << ref.releaseMs << " ms");
    REQUIRE (ref.finalCut > 3.0);
    REQUIRE (ref.finalCut < 11.0);   // inside the cap, so the time laws are visible
    CHECK (ref.attackMs > 0.0);
    CHECK (ref.releaseMs > ref.attackMs);   // slower release than attack, as set

    for (const auto& [sr, block] : std::vector<std::pair<double, int>> { { 48000.0, 64 }, { 48000.0, 127 }, { 48000.0, 1024 }, { 44100.0, 512 }, { 96000.0, 512 }, { 88200.0, 256 } })
    {
        INFO ("sample rate " << sr << " block " << block);
        const auto t = measure (sr, block);
        INFO ("attack " << t.attackMs << " ms, release " << t.releaseMs << " ms, final cut " << t.finalCut << " dB");
        CHECK (std::fabs (t.finalCut - ref.finalCut) < 1.5);
        CHECK (std::fabs (t.attackMs - ref.attackMs) <= 0.35 * ref.attackMs + 10.0);
        CHECK (std::fabs (t.releaseMs - ref.releaseMs) <= 0.35 * ref.releaseMs + 20.0);
    }
}
TEST_CASE ("Mr. Soother T06 the analytic helpers follow the specified tilt, window, band and limit rules", "[dsp][mrSoother][soother]")
{
    auto fx = makeFx (Cfg {});

    SECTION ("Detail, attack and release tilts: 500 Hz to 2 kHz in log frequency, with the stated clamps")
    {
        fx->setParam (soo::detailIndex, 50.0f);
        fx->setParam (soo::tiltDetailLoIndex, -18.0f);
        fx->setParam (soo::tiltDetailHiIndex, 20.0f);
        CHECK (soo::detailAt (*fx, 100.0) == Approx (32.0).margin (0.01));
        CHECK (soo::detailAt (*fx, 500.0) == Approx (32.0).margin (0.01));
        CHECK (soo::detailAt (*fx, 2000.0) == Approx (70.0).margin (0.01));
        CHECK (soo::detailAt (*fx, 12000.0) == Approx (70.0).margin (0.01));
        const double mid = soo::detailAt (*fx, 1000.0);
        CHECK (mid > 32.0);
        CHECK (mid < 70.0);
        fx->setParam (soo::detailIndex, 95.0f);
        CHECK (soo::detailAt (*fx, 8000.0) == Approx (100.0).margin (0.01));   // constrained to 0 .. 100
        fx->setParam (soo::detailIndex, 10.0f);
        CHECK (soo::detailAt (*fx, 100.0) == Approx (0.0).margin (0.01));

        fx->setParam (soo::attackMsIndex, 10.0f);
        fx->setParam (soo::tiltAttackLoIndex, 1.0f);
        fx->setParam (soo::tiltAttackHiIndex, -1.0f);
        CHECK (soo::attackMsAt (*fx, 100.0) == Approx (20.0).margin (0.01));    // 2 ^ +1 times the base
        CHECK (soo::attackMsAt (*fx, 5000.0) == Approx (5.0).margin (0.01));    // 2 ^ -1 times the base
        const double a1k = soo::attackMsAt (*fx, 1000.0);
        CHECK (a1k > 5.0);
        CHECK (a1k < 20.0);
        fx->setParam (soo::attackMsIndex, 100.0f);
        fx->setParam (soo::tiltAttackLoIndex, 2.0f);
        CHECK (soo::attackMsAt (*fx, 100.0) == Approx (400.0).margin (0.01));   // clamped at 400 ms
        fx->setParam (soo::attackMsIndex, 1.0f);
        fx->setParam (soo::tiltAttackHiIndex, -2.0f);
        CHECK (soo::attackMsAt (*fx, 9000.0) == Approx (0.25).margin (0.001));  // clamped at 0.25 ms

        fx->setParam (soo::releaseMsIndex, 600.0f);
        fx->setParam (soo::tiltReleaseLoIndex, 2.0f);
        CHECK (soo::releaseMsAt (*fx, 100.0) == Approx (2400.0).margin (0.01)); // clamped at 2400 ms
        fx->setParam (soo::releaseMsIndex, 20.0f);
        fx->setParam (soo::tiltReleaseHiIndex, -2.0f);
        CHECK (soo::releaseMsAt (*fx, 9000.0) == Approx (5.0).margin (0.001));  // clamped at 5 ms
    }

    SECTION ("the detector window orders its edges and tapers; the program is never filtered by it")
    {
        fx->setParam (soo::lowHzIndex, 500.0f);
        fx->setParam (soo::highHzIndex, 4000.0f);
        CHECK (soo::windowWeightAt (*fx, 1500.0) == Approx (1.0).margin (0.01));
        CHECK (soo::windowWeightAt (*fx, 100.0) < 0.05);
        CHECK (soo::windowWeightAt (*fx, 15000.0) < 0.05);
        CHECK (soo::windowWeightAt (*fx, 500.0) < 0.01);              // zero at the edge itself, then a smooth taper inwards
        const double taperLow = soo::windowWeightAt (*fx, 600.0), taperHigh = soo::windowWeightAt (*fx, 3500.0);
        CHECK (taperLow > 0.05);
        CHECK (taperLow < 0.95);
        CHECK (taperHigh > 0.05);
        CHECK (taperHigh < 0.95);
        CHECK (soo::windowWeightAt (*fx, 520.0) < taperLow);
        fx->setParam (soo::lowHzIndex, 4000.0f);   // reversed edges are put in order
        fx->setParam (soo::highHzIndex, 500.0f);
        CHECK (soo::windowWeightAt (*fx, 1500.0) == Approx (1.0).margin (0.01));
        CHECK (soo::windowWeightAt (*fx, 100.0) < 0.05);
        fx->setParam (soo::lowHzIndex, 20.0f);
        fx->setParam (soo::highHzIndex, 20000.0f);
        for (const double f : { 25.0, 200.0, 1000.0, 8000.0 })
            CHECK (soo::windowWeightAt (*fx, f) > 0.0);
    }

    SECTION ("band sensitivities combine as signed dB and a disabled slot contributes nothing")
    {
        for (int b = 0; b < 8; ++b)
            fx->setParam (soo::bandParam (b, soo::bEnabled), 0.0f);
        CHECK (soo::sensitivityDbAt (*fx, 1000.0) == Approx (0.0).margin (1.0e-6));
        setBand (*fx, 2, soo::Shape::bell, 1000.0f, 12.0f, 1.0f);
        CHECK (soo::sensitivityDbAt (*fx, 1000.0) == Approx (12.0).margin (0.05));
        CHECK (soo::bandSensitivityDbAt (*fx, 2, 1000.0) == Approx (12.0).margin (0.05));
        CHECK (soo::bandSensitivityDbAt (*fx, 0, 1000.0) == Approx (0.0).margin (1.0e-6));
        CHECK (std::fabs (soo::sensitivityDbAt (*fx, 16000.0)) < 0.5);
        setBand (*fx, 3, soo::Shape::bell, 1000.0f, -4.0f, 1.0f);
        CHECK (soo::sensitivityDbAt (*fx, 1000.0) == Approx (8.0).margin (0.1));
        fx->setParam (soo::bandParam (3, soo::bEnabled), 0.0f);
        CHECK (soo::sensitivityDbAt (*fx, 1000.0) == Approx (12.0).margin (0.05));
        // A high shelf raises sensitivity up high only; a low cut weights the lows down.
        setBand (*fx, 4, soo::Shape::highShelf, 4000.0f, 6.0f);
        CHECK (soo::bandSensitivityDbAt (*fx, 4, 12000.0) > 4.0);
        CHECK (std::fabs (soo::bandSensitivityDbAt (*fx, 4, 200.0)) < 1.0);
    }

    SECTION ("a cut in dB maps to a wet gain at or below unity")
    {
        CHECK (soo::cutDbToGain (0.0) == Approx (1.0));
        CHECK (soo::cutDbToGain (6.0) == Approx (std::pow (10.0, -6.0 / 20.0)).epsilon (1.0e-4));
        CHECK (soo::cutDbToGain (12.0) < soo::cutDbToGain (3.0));
        CHECK (soo::cutDbToGain (3.0) < 1.0);
    }
}

TEST_CASE ("Mr. Soother T06 gain staging: Wet Trim touches the wet only, Mix is a linear crossfade, Output is last, Delta ignores all three", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const double f = 3000.0;
    const size_t n = secondsToSamples (1.0, sr);
    const Stereo in = dualMono (sineVec (n, f, 0.25, sr));
    const size_t begin = secondsToSamples (0.4, sr);

    // A frozen cut of 12 dB around the partial gives a stationary, known wet gain.
    auto complexGain = [&] (float wetTrim, float mixPct, float outDb, bool delta)
    {
        Cfg c;
        c.wetTrimDb = wetTrim; c.mix = mixPct; c.outDb = outDb;
        auto fx = makeFx (c);
        soo::setFrozenCut (*fx, f, 12.0, 0.5);
        if (delta)
            soo::setAuditionMode (*fx, soo::AuditionMode::delta);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto out = processed (*fx, in);
        const size_t count = cycleWindow (f, sr, 0.3);
        return project (out.l, f, sr, begin + lat, count) / project (in.l, f, sr, begin, count);
    };

    const Cd wet = complexGain (0.0f, 100.0f, 0.0f, false);   // Mix 100: the wet signal alone
    INFO ("wet gain " << toDb (std::abs (wet)) << " dB");
    REQUIRE (toDb (std::abs (wet)) < -6.0);   // the cut is really there
    REQUIRE (toDb (std::abs (wet)) > -13.0);

    const double trimUp = std::pow (10.0, 6.0 / 20.0), trimDown = std::pow (10.0, -6.0 / 20.0);
    CHECK (std::abs (complexGain (6.0f, 100.0f, 0.0f, false) - wet * trimUp) < 0.01 * std::abs (wet));
    CHECK (std::abs (complexGain (-6.0f, 100.0f, 0.0f, false) - wet * trimDown) < 0.01 * std::abs (wet));

    // Mix is a linear crossfade between the aligned dry (gain 1) and the trimmed wet.
    for (const float mixPct : { 0.0f, 25.0f, 50.0f, 80.0f })
    {
        const double m = static_cast<double> (mixPct) / 100.0;
        const Cd expected = (1.0 - m) * Cd (1.0, 0.0) + m * wet * trimUp;
        INFO ("mix " << mixPct);
        CHECK (std::abs (complexGain (6.0f, mixPct, 0.0f, false) - expected) < 0.01);
    }

    // Output is applied after the blend.
    const Cd blend = complexGain (0.0f, 50.0f, 0.0f, false);
    CHECK (std::abs (complexGain (0.0f, 50.0f, 6.0f, false) - blend * trimUp) < 0.01 * std::abs (blend));
    CHECK (std::abs (complexGain (0.0f, 50.0f, -12.0f, false) - blend * std::pow (10.0, -12.0 / 20.0)) < 0.01 * std::abs (blend));

    // Delta is the aligned dry minus the wet, before Wet Trim, Mix and Output.
    const Cd expectedDelta = Cd (1.0, 0.0) - wet;
    for (const auto& [trim, mixPct, outDb] : std::vector<std::tuple<float, float, float>> { { 0.0f, 100.0f, 0.0f }, { 6.0f, 30.0f, 12.0f }, { -12.0f, 0.0f, -12.0f } })
    {
        INFO ("trim " << trim << " mix " << mixPct << " out " << outDb);
        CHECK (std::abs (complexGain (trim, mixPct, outDb, true) - expectedDelta) < 0.02);
    }
}

TEST_CASE ("Mr. Soother T04 M/S processing is reversible: transparent at zero Depth for L/R, mono, side-only and polarity-flipped programs", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (0.8, sr);
    const auto a = pinkNoise (n, 701u, 0.2), b = pinkNoise (n, 702u, 0.2);
    std::vector<float> flipped = b;
    for (auto& x : flipped)
        x = -x;
    const std::vector<Stereo> programs { { a, b }, { a, a }, { a, std::vector<float> (a.size()) }, { a, flipped }, { std::vector<float> (a.size()), b } };
    for (const int stereoMode : { 0, 1 })
        for (const int lowLatency : { 0, 1 })
        {
            Cfg c;
            c.depth = 0.0f; c.stereoMode = static_cast<float> (stereoMode); c.lowLatency = static_cast<float> (lowLatency);
            for (size_t k = 0; k < programs.size(); ++k)
            {
                INFO ("stereo " << stereoMode << " tracking " << lowLatency << " program " << k);
                auto fx = makeFx (c);
                const size_t lat = static_cast<size_t> (fx->latencySamples());
                const auto out = processed (*fx, programs[k]);
                CHECK (maxDiff (out.l, programs[k].l, lat, secondsToSamples (0.1, sr), n - lat - 1) < kNull100);
                CHECK (maxDiff (out.r, programs[k].r, lat, secondsToSamples (0.1, sr), n - lat - 1) < kNull100);
            }
        }
}
// =================================================================================================
// T07: latency and phase
// =================================================================================================
TEST_CASE ("Mr. Soother T07 the reported latency equals the measured impulse delay on every path", "[dsp][mrSoother][soother]")
{
    CHECK (soo::frameSizeFor (44100.0) == 1024);
    CHECK (soo::frameSizeFor (48000.0) == 1024);
    CHECK (soo::frameSizeFor (50000.0) == 1024);
    CHECK (soo::frameSizeFor (88200.0) == 2048);
    CHECK (soo::frameSizeFor (96000.0) == 2048);
    CHECK (soo::frameSizeFor (100000.0) == 2048);
    CHECK (soo::frameSizeFor (176400.0) == 4096);
    CHECK (soo::frameSizeFor (192000.0) == 4096);
    CHECK (soo::hopFor (1024, soo::Quality::normal) == 256);
    CHECK (soo::hopFor (1024, soo::Quality::high) == 128);
    CHECK (soo::hopFor (1024, soo::Quality::ultra) == 64);
    CHECK (soo::latencyFor (48000.0, true) == 0);
    CHECK (soo::latencyFor (48000.0, false) == 1024);

    int rows = 0;
    for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
    {
        const int expected = soo::frameSizeFor (sr);
        for (const int quality : { 0, 1, 2 })
            for (const int phase : { 0, 1 })
                for (const int lowLatency : { 0, 1 })
                {
                    Cfg c;
                    c.quality = static_cast<float> (quality); c.phase = static_cast<float> (phase); c.lowLatency = static_cast<float> (lowLatency);
                    INFO ("sr " << sr << " quality " << quality << " phase " << phase << " lowLatency " << lowLatency);
                    auto fx = makeFx (c, sr);
                    const int reported = fx->latencySamples();
                    CHECK (reported == (lowLatency != 0 ? 0 : expected));
                    CHECK (reported == soo::latencyFor (sr, lowLatency != 0));
                    soo::setFrozenCut (*fx, 3000.0, 6.0, 0.5);   // a fixed gain target, so the impulse really passes through a filter
                    const auto h = impulseResponse (*fx, static_cast<size_t> (expected) + 6144, 1024);
                    REQUIRE (allFinite (h));
                    CHECK (static_cast<int> (peakIndex (h)) == reported);
                    CHECK (soo::readTelemetry (*fx).latencySamples == reported);
                    CHECK (soo::readTelemetry (*fx).latencyMs == Approx (1000.0 * reported / sr).margin (0.01));
                    if (lowLatency != 0)
                    {
                        CHECK (soo::readTelemetry (*fx).activeLowLatency);
                        CHECK (soo::readTelemetry (*fx).activeQuality == soo::Quality::normal);   // Normal and Minimum while tracking
                        CHECK (soo::readTelemetry (*fx).activePhase == soo::Phase::minimum);
                    }
                    else
                    {
                        CHECK (static_cast<int> (soo::readTelemetry (*fx).activeQuality) == quality);
                        CHECK (static_cast<int> (soo::readTelemetry (*fx).activePhase) == phase);
                    }
                    ++rows;
                }
    }
    CHECK (rows == 48);
}

TEST_CASE ("Mr. Soother T07 switching tracking commits at the next block, and the stored choices come back", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    Cfg c;
    c.quality = 2.0f; c.phase = 1.0f;
    auto fx = makeFx (c);
    CHECK (fx->latencySamples() == 1024);
    std::vector<float> a (512, 0.0f), b (512, 0.0f);
    auto settle = [&]   // telemetry is published about 30 times a second
    {
        for (int i = 0; i < 12; ++i)
            fx->process (a.data(), b.data(), 512, nullptr, nullptr, 120.0);
    };
    settle();
    CHECK (soo::readTelemetry (*fx).activeQuality == soo::Quality::ultra);
    CHECK (soo::readTelemetry (*fx).activePhase == soo::Phase::linear);

    fx->setParam (soo::lowLatencyIndex, 1.0f);
    // The host reads the latency on the message thread before playback: the new value may already be visible (pending)...
    CHECK ((fx->latencySamples() == 1024 || fx->latencySamples() == 0));
    fx->process (a.data(), b.data(), 512, nullptr, nullptr, 120.0);   // ...and the switch itself happens at the next block.
    CHECK (fx->latencySamples() == 0);      // committed at the very next block
    settle();
    CHECK (soo::readTelemetry (*fx).activeQuality == soo::Quality::normal);
    CHECK (soo::readTelemetry (*fx).activePhase == soo::Phase::minimum);
    CHECK (fx->param (soo::qualityIndex) == 2.0f);   // the requested settings are kept
    CHECK (fx->param (soo::phaseIndex) == 1.0f);

    fx->setParam (soo::lowLatencyIndex, 0.0f);
    fx->process (a.data(), b.data(), 512, nullptr, nullptr, 120.0);
    CHECK (fx->latencySamples() == 1024);
    settle();
    CHECK (soo::readTelemetry (*fx).activeQuality == soo::Quality::ultra);
    CHECK (soo::readTelemetry (*fx).activePhase == soo::Phase::linear);

    // A new prepare at another rate reconfigures the latency, and a reset keeps it.
    fx->prepare (96000.0, 512);
    fx->process (a.data(), b.data(), 512, nullptr, nullptr, 120.0);
    CHECK (fx->latencySamples() == 2048);
    fx->reset();
    CHECK (fx->latencySamples() == 2048);
    fx->prepare (sr, 512);
    fx->process (a.data(), b.data(), 512, nullptr, nullptr, 120.0);
    CHECK (fx->latencySamples() == 1024);
}

TEST_CASE ("Mr. Soother T07 Minimum Phase has no pre-ringing on a frozen gain target and Linear Phase is symmetric", "[dsp][mrSoother][soother]")
{
    for (const double sr : { 48000.0, 96000.0 })
    {
        const int lat = soo::frameSizeFor (sr);
        for (const int quality : { 0, 2 })
        {
            INFO ("sr " << sr << " quality " << quality);
            double preMin = 0.0, postMin = 0.0, preLin = 0.0, postLin = 0.0;
            for (const int phase : { 0, 1 })
            {
                Cfg c;
                c.quality = static_cast<float> (quality); c.phase = static_cast<float> (phase);
                auto fx = makeFx (c, sr);
                REQUIRE (fx->latencySamples() == lat);
                soo::setFrozenCut (*fx, 1000.0, 12.0, 0.15);   // a deep, narrow cut
                const auto h = impulseResponse (*fx, static_cast<size_t> (lat) + 8192, 1024);
                REQUIRE (allFinite (h));
                double pre = 0.0, post = 0.0;
                for (size_t i = 0; i < h.size(); ++i)
                {
                    const double e = static_cast<double> (h[i]) * static_cast<double> (h[i]);
                    if (static_cast<int> (i) < lat - 4)
                        pre += e;
                    else if (static_cast<int> (i) > lat + 4)
                        post += e;
                }
                // The direct path still arrives at the reported delay.
                CHECK (static_cast<int> (peakIndex (h)) == lat);
                (phase == 0 ? preMin : preLin) = pre;
                (phase == 0 ? postMin : postLin) = post;
            }
            INFO ("Minimum: pre " << preMin << " post " << postMin << "; Linear: pre " << preLin << " post " << postLin);
            CHECK (postMin > 1.0e-6);   // the cut really rings
            CHECK (postLin > 1.0e-6);
            CHECK (preMin < postMin * 1.0e-3);                    // causal: no energy before the delayed direct sound
            CHECK (preLin > preMin * 100.0);                      // the symmetric kernel does ring before it
            CHECK (preLin == Approx (postLin).epsilon (0.35));    // and the ringing is mirrored around the delay
        }
    }
}

// =================================================================================================
// T08: state and presets
// =================================================================================================
namespace
{
    const std::vector<std::string>& sootherCodes()
    {
        static const std::vector<std::string> codes {
            "R01", "R02", "R03", "R04", "R05", "R06", "R07", "R08", "R09", "R10", "R11",
            "V01", "V02", "V03", "V04", "V05", "V06", "V07", "V08", "V09",
            "D01", "D02", "D03", "D04", "D05", "D06",
            "G01", "G02", "G03", "G04", "G05",
            "K01", "K02", "K03", "K04",
            "B01", "B02", "B03",
            "M01", "M02", "M03", "M04", "M05",
            "I00" };
        return codes;
    }

    void randomizeEverything (Effect& fx, std::uint32_t seed)
    {
        Lcg g (seed);
        const auto& specs = paramSpecs (EffectType::mrSoother);
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const float u = static_cast<float> (0.5 * (g.next() + 1.0));
            fx.setParam (static_cast<int> (i), specs[i].min + (specs[i].max - specs[i].min) * u);
        }
    }

    bool printableAscii (const std::string& s)
    {
        for (const unsigned char c : s)
            if (c < 0x20 || c > 0x7E)
                return false;
        return true;
    }

    bool validUi (const soo::UiState& s)
    {
        const bool plot = s.plotRangeDb == 3 || s.plotRangeDb == 6 || s.plotRangeDb == 9 || s.plotRangeDb == 12 || s.plotRangeDb == 18;
        return plot && (s.viewMode == 0 || s.viewMode == 1) && s.selectedBand >= -1 && s.selectedBand <= 7
            && s.savedQuality >= 0 && s.savedQuality <= 2 && (s.savedPhase == 0 || s.savedPhase == 1);
    }
}

TEST_CASE ("Mr. Soother T08 all 44 factory presets load from randomized prior states and render finite audio", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    REQUIRE (sootherCodes().size() == 44);
    const size_t n = secondsToSamples (0.4, sr);
    const auto in = program (n, sr, 401u, 0.1);
    const auto key = keyPartials (n, sr, 0.3);
    const float inPeak = std::max (peakOf (in.l), peakOf (in.r));
    std::uint32_t seed = 1000u;

    for (const auto& code : sootherCodes())
    {
        INFO ("preset " << code);
        EffectType type = EffectType::eq;
        const auto* preset = findBuiltInPreset ("mrSoother" + code, &type);
        REQUIRE (preset != nullptr);
        const auto values = valuesFor (EffectType::mrSoother, *preset);

        auto fx = makeFx (sr);
        randomizeEverything (*fx, ++seed);
        {   // run a little in the random state so the effect holds real history
            Stereo warm = in;
            run (*fx, warm, 512, fx->param (soo::keyModeIndex) > 0.5f ? &key : nullptr);
            for (const float v : warm.l)
                REQUIRE (std::isfinite (v));
        }
        for (size_t i = 0; i < values.size(); ++i)
            fx->setParam (static_cast<int> (i), values[i]);
        for (size_t i = 0; i < values.size(); ++i)
            CHECK (fx->param (static_cast<int> (i)) == Approx (values[i]).margin (1.0e-6));

        const bool external = values[static_cast<size_t> (soo::keyModeIndex)] > 0.5f;
        // Once without a key (Missing is safe), once with one.
        for (const bool withKey : { false, true })
        {
            fx->reset();
            Stereo io = in;
            run (*fx, io, 512, withKey && external ? &key : nullptr);
            REQUIRE (allFinite (io.l));
            REQUIRE (allFinite (io.r));
            CHECK (std::max (peakOf (io.l), peakOf (io.r)) < inPeak * 1.5f + 0.01f);
            const auto tel = soo::readTelemetry (*fx);
            CHECK (tel.latencySamples == 1024);
            CHECK (static_cast<int> (tel.activeQuality) == static_cast<int> (values[static_cast<size_t> (soo::qualityIndex)]));
            const float cap = values[static_cast<size_t> (soo::maxCutDbIndex)];
            CHECK (tel.deepestCutDb <= cap + 0.1f);
            if (external)
                CHECK (tel.keyStatus == (withKey ? soo::KeyStatus::connectedActive : soo::KeyStatus::missing));
            else
                CHECK (tel.keyStatus == soo::KeyStatus::internal);
        }
    }
}

TEST_CASE ("Mr. Soother T08 Clean reference at zero Depth is transparent whatever the bands say", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    auto fx = makeFx (sr);
    loadPreset (*fx, "I00");
    for (int b = 0; b < 8; ++b)
        setBand (*fx, b, soo::Shape::bell, 400.0f * static_cast<float> (b + 1), 12.0f, 8.0f);   // eight hot bands
    commit (*fx);
    const auto in = pinkWithTone (secondsToSamples (1.0, sr), sr, 1600.0, 411u, 0.05, 24.0);
    const int lat = fx->latencySamples();
    const auto out = processed (*fx, in);
    CHECK (maxDiff (out.l, in.l, static_cast<size_t> (lat), secondsToSamples (0.1, sr), in.size() - static_cast<size_t> (lat) - 1) < kNull100);
}

TEST_CASE ("Mr. Soother T08 the saved state is printable ASCII, bounded, round-trips, and never carries live state", "[dsp][mrSoother][soother]")
{
    auto fx = makeFx (Cfg {});
    const std::string def = fx->saveState();
    CHECK_FALSE (def.empty());
    CHECK (def.size() <= 65536);
    CHECK (printableAscii (def));
    CHECK (def.find ('\n') == std::string::npos);

    // encode / decode round trips for each field.
    std::vector<soo::UiState> states;
    for (const bool lockQ : { false, true })
        for (const int plot : { 3, 6, 9, 12, 18 })
            for (const int view : { 0, 1 })
            {
                soo::UiState s;
                s.qualityLock = lockQ; s.lowLatencyLock = ! lockQ; s.plotRangeDb = plot; s.viewMode = view;
                s.presetDrawerOpen = view == 1; s.selectedBand = (plot + view) % 9 - 1; s.savedQuality = plot % 3; s.savedPhase = view;
                states.push_back (s);
            }
    for (const auto& s : states)
    {
        const std::string text = soo::encodeState (s);
        CHECK (printableAscii (text));
        CHECK (text.size() <= 65536);
        soo::UiState back;
        REQUIRE (soo::decodeState (text, back));
        CHECK (back.qualityLock == s.qualityLock);
        CHECK (back.lowLatencyLock == s.lowLatencyLock);
        CHECK (back.plotRangeDb == s.plotRangeDb);
        CHECK (back.viewMode == s.viewMode);
        CHECK (back.presetDrawerOpen == s.presetDrawerOpen);
        CHECK (back.selectedBand == s.selectedBand);
        CHECK (back.savedQuality == s.savedQuality);
        CHECK (back.savedPhase == s.savedPhase);

        auto live = makeFx (Cfg {});
        soo::setUiState (*live, s);
        CHECK (live->saveState() == text);
        auto restored = makeFx (Cfg {});
        restored->loadState (text);
        const auto got = soo::uiState (*restored);
        CHECK (got.plotRangeDb == s.plotRangeDb);
        CHECK (got.selectedBand == s.selectedBand);
        CHECK (restored->saveState() == text);
    }

    // The state is UI-only: loading it never moves a parameter, and live state is never part of it.
    auto a = makeFx (Cfg {});
    randomizeEverything (*a, 55u);
    std::vector<float> paramsBefore;
    for (int i = 0; i < soo::paramCount; ++i)
        paramsBefore.push_back (a->param (i));
    const std::string before = a->saveState();
    soo::setAuditionMode (*a, soo::AuditionMode::delta);
    soo::setBypass (*a, true);
    CHECK (a->saveState() == before);
    soo::setBypass (*a, false);
    a->loadState (soo::encodeState (states.front()));
    for (int i = 0; i < soo::paramCount; ++i)
        CHECK (a->param (i) == paramsBefore[static_cast<size_t> (i)]);

    // Out-of-range UI values are bounded when set.
    soo::UiState wild;
    wild.plotRangeDb = 7; wild.viewMode = 5; wild.selectedBand = 99; wild.savedQuality = 9; wild.savedPhase = 4;
    soo::setUiState (*a, wild);
    CHECK (validUi (soo::uiState (*a)));
    CHECK (printableAscii (a->saveState()));
}

TEST_CASE ("Mr. Soother T08 malformed state is rejected without harm", "[dsp][mrSoother][soother]")
{
    auto fx = makeFx (Cfg {});
    soo::UiState custom;
    custom.plotRangeDb = 6; custom.viewMode = 1; custom.selectedBand = 2; custom.presetDrawerOpen = true;
    soo::setUiState (*fx, custom);
    const std::string good = fx->saveState();
    REQUIRE (printableAscii (good));

    std::vector<std::string> bad {
        "", " ", "garbage", "|||||||", "not a soother state", std::string (70000, 'x'), std::string (70000, '|'),
        std::string ("\x01\x02\x03\xFF\xFE", 5), std::string ("caf\xC3\xA9"), "mrSoother|", "9999|1|2|3|4|5|6|7|8|9",
        good + "|extra|fields|beyond|the|format", good.substr (0, good.size() / 2), "1|2|3", std::string (1, '\0') + good };
    for (size_t k = 0; k < bad.size(); ++k)
    {
        INFO ("malformed case " << k);
        soo::UiState out;
        const bool ok = soo::decodeState (bad[k], out);
        if (! ok)
            CHECK (validUi (out));   // left at defaults
        else
            CHECK (validUi (out));   // or clamped into range, never out of range

        fx->loadState (bad[k]);
        const auto ui = soo::uiState (*fx);
        CHECK (validUi (ui));
        CHECK (printableAscii (fx->saveState()));
        CHECK (fx->saveState().size() <= 65536);
        if (! ok)
        {
            // A rejected state never leaves anything invalid behind: the editor state is either untouched or back at its defaults.
            const std::string now = fx->saveState();
            soo::UiState defaults;
            CHECK ((now == good || now == soo::encodeState (defaults)));
        }
        soo::setUiState (*fx, custom);
    }

    // A deterministic fuzz: single-character mutations of a valid state never produce an invalid state.
    Lcg g (4242u);
    int accepted = 0, rejected = 0;
    for (int i = 0; i < 600; ++i)
    {
        std::string text = good;
        const size_t pos = static_cast<size_t> ((g.next() + 1.0) * 0.5 * static_cast<double> (text.size() - 1));
        text[pos] = static_cast<char> (0x20 + static_cast<int> ((g.next() + 1.0) * 47.0));
        soo::UiState out;
        (soo::decodeState (text, out) ? accepted : rejected)++;
        CHECK (validUi (out));
        fx->loadState (text);
        CHECK (validUi (soo::uiState (*fx)));
        CHECK (printableAscii (fx->saveState()));
    }
    CHECK (accepted + rejected == 600);

    // The exact state a valid save produces is accepted.
    soo::UiState out;
    CHECK (soo::decodeState (good, out));
    CHECK (out.plotRangeDb == 6);
    CHECK (out.viewMode == 1);
    CHECK (out.selectedBand == 2);
    CHECK (out.presetDrawerOpen);
}

// =================================================================================================
// T10: real-time safety and stress
// =================================================================================================
TEST_CASE ("Mr. Soother T10 every sample rate and block size renders finite, equal audio", "[dsp][mrSoother][soother]")
{
    const std::array<int, 8> blocks { 1, 17, 32, 64, 127, 256, 512, 1024 };
    for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
    {
        INFO ("sample rate " << sr);
        const size_t n = secondsToSamples (sr > 100000.0 ? 0.3 : 0.4, sr);
        const auto in = program (n, sr, 501u);
        const auto key = keyPartials (n, sr, 0.3);

        for (const bool tracking : { false, true })
        {
            Cfg c;
            c.lowLatency = tracking ? 1.0f : 0.0f; c.depth = 90.0f; c.maxCutDb = 9.0f; c.keyMode = 1.0f;   // exercise the external key too
            c.quality = tracking ? 0.0f : 1.0f;
            std::map<int, Stereo> outputs;
            for (const int block : blocks)
            {
                INFO ("tracking " << tracking << " block " << block);
                auto fx = makeFx (c, sr, 1024);
                auto out = processed (*fx, in, block, &key);
                REQUIRE (allFinite (out.l));
                REQUIRE (allFinite (out.r));
                CHECK (std::max (peakOf (out.l), peakOf (out.r)) < 2.0f);
                CHECK (fx->latencySamples() == soo::latencyFor (sr, tracking));
                outputs[block] = std::move (out);
            }
            // Every block size renders the same audio as one 512-sample pass.
            const auto& reference = outputs[512];
            for (const int block : blocks)
            {
                const auto& out = outputs[block];
                float worst = 0.0f;
                for (size_t i = 0; i < n; ++i)
                    worst = std::max (worst, std::max (std::fabs (out.l[i] - reference.l[i]), std::fabs (out.r[i] - reference.r[i])));
                INFO ("sr " << sr << " tracking " << tracking << " block " << block << ": worst difference " << toDb (worst) << " dBFS");
                CHECK (worst < kNull90);
            }
        }
    }
}
TEST_CASE ("Mr. Soother T10 variable block sizes, zero-length blocks and oversized blocks", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (0.8, sr);
    const auto in = program (n, sr, 511u);
    Cfg c;
    c.depth = 90.0f; c.maxCutDb = 9.0f;

    auto reference = makeFx (c, sr, 512);
    const auto ref = processed (*reference, in, 512);

    SECTION ("random block sizes up to the prepared maximum, with zero-length calls in between")
    {
        auto fx = makeFx (c, sr, 1024);
        Stereo io = in;
        Lcg g (9u);
        size_t pos = 0;
        while (pos < n)
        {
            fx->process (io.l.data() + pos, io.r.data() + pos, 0, nullptr, nullptr, 120.0);   // zero-length call
            const size_t len = std::min (n - pos, static_cast<size_t> (1 + static_cast<int> ((g.next() + 1.0) * 0.5 * 1023.0)));
            fx->process (io.l.data() + pos, io.r.data() + pos, static_cast<int> (len), nullptr, nullptr, 120.0);
            pos += len;
        }
        fx->process (nullptr, nullptr, 0, nullptr, nullptr, 120.0);   // null buffers with no samples are safe
        float worst = 0.0f;
        for (size_t i = 0; i < n; ++i)
            worst = std::max (worst, std::fabs (io.l[i] - ref.l[i]));
        CHECK (worst < kNull90);
    }

    SECTION ("a block larger than the prepared maximum is chunked, not truncated")
    {
        auto fx = makeFx (c, sr, 256);
        Stereo io = in;
        fx->process (io.l.data(), io.r.data(), static_cast<int> (n), nullptr, nullptr, 120.0);
        REQUIRE (allFinite (io.l));
        float worst = 0.0f;
        for (size_t i = 0; i < n; ++i)
            worst = std::max (worst, std::fabs (io.l[i] - ref.l[i]));
        CHECK (worst < kNull90);
    }

    SECTION ("a reset and a re-prepare give the same result as a new instance")
    {
        auto fx = makeFx (c, sr, 512);
        Stereo junk = program (secondsToSamples (0.3, sr), sr, 3u);
        run (*fx, junk);
        fx->reset();
        const auto again = processed (*fx, in, 512);
        CHECK (maxDiff (again.l, ref.l, 0, 0, n) < kNull90);
        fx->prepare (sr, 512);
        commit (*fx);
        const auto third = processed (*fx, in, 512);
        CHECK (maxDiff (third.l, ref.l, 0, 0, n) < kNull90);
    }
}

TEST_CASE ("Mr. Soother T10 NaN, infinity and denormal input never reaches the output", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (2.0, sr);

    for (const int lowLatency : { 0, 1 })
    {
        INFO ("tracking " << lowLatency);
        Cfg c;
        c.lowLatency = static_cast<float> (lowLatency); c.depth = 80.0f;
        auto fx = makeFx (c);
        auto in = program (n, sr, 521u);
        const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
        in.l[3000] = nan; in.r[3000] = nan;
        in.l[9000] = inf; in.l[9001] = -inf; in.r[9500] = inf;
        for (size_t i = 20000; i < 20300; ++i)
            in.l[i] = (i % 2 == 0) ? nan : 1.0e30f;
        const auto out = processed (*fx, in, 256);
        REQUIRE (allFinite (out.l));
        REQUIRE (allFinite (out.r));
        CHECK (peakOf (out.l) < 100.0f);   // hostile finite spikes (1e30) are bounded, never passed through

        // After the burst the effect is healthy again: a clean second pass matches a fresh instance's level.
        const auto clean = program (secondsToSamples (1.0, sr), sr, 522u);
        const auto healthy = processed (*fx, clean, 256);
        auto fresh = makeFx (c);
        const auto expected = processed (*fresh, clean, 256);
        REQUIRE (allFinite (healthy.l));
        const size_t from = secondsToSamples (0.5, sr), to = clean.size();
        CHECK (std::fabs (toDb (rmsOf (healthy.l, from, to)) - toDb (rmsOf (expected.l, from, to))) < 1.0);
    }

    SECTION ("denormal-range input and decaying tails stay finite and quiet")
    {
        auto fx = makeFx (Cfg {});
        Stereo tiny { whiteNoise (n, 531u, 1.0e-39), whiteNoise (n, 532u, 1.0e-39) };
        const auto out = processed (*fx, tiny, 128);
        REQUIRE (allFinite (out.l));
        CHECK (peakOf (out.l) < 1.0e-6f);

        Stereo decay = program (secondsToSamples (0.3, sr), sr, 533u);
        decay.l.resize (n, 0.0f);
        decay.r.resize (n, 0.0f);
        for (size_t i = secondsToSamples (0.3, sr); i < n; ++i)
            decay.l[i] = decay.r[i] = static_cast<float> (1.0e-3 * std::exp (-static_cast<double> (i - secondsToSamples (0.3, sr)) / 4000.0));
        auto fx2 = makeFx (Cfg {});
        const auto out2 = processed (*fx2, decay, 256);
        REQUIRE (allFinite (out2.l));
        REQUIRE (allFinite (out2.r));
    }

    SECTION ("rapid automation of every parameter while processing stays finite")
    {
        auto fx = makeFx (Cfg {});
        const auto in = program (n, sr, 541u);
        Stereo io = in;
        Lcg g (31u);
        const auto& specs = paramSpecs (EffectType::mrSoother);
        for (size_t pos = 0; pos < n; pos += 64)
        {
            for (int k = 0; k < 6; ++k)
            {
                const size_t i = static_cast<size_t> ((g.next() + 1.0) * 0.5 * 79.0);
                const float u = static_cast<float> (0.5 * (g.next() + 1.0));
                fx->setParam (static_cast<int> (i), specs[i].min + (specs[i].max - specs[i].min) * u);
            }
            const int len = static_cast<int> (std::min<size_t> (64, n - pos));
            fx->process (io.l.data() + pos, io.r.data() + pos, len, nullptr, nullptr, 120.0);
        }
        REQUIRE (allFinite (io.l));
        REQUIRE (allFinite (io.r));
        CHECK (std::max (peakOf (io.l), peakOf (io.r)) < 8.0f);
    }
}

TEST_CASE ("Mr. Soother T10 many instances share nothing", "[dsp][mrSoother][soother]")
{
    constexpr double sr = 48000.0;
    const size_t n = secondsToSamples (0.6, sr);
    const auto in = program (n, sr, 551u);
    Cfg c;
    c.depth = 90.0f;
    auto lone = makeFx (c);
    const auto expected = processed (*lone, in);

    std::vector<FxPtr> many;
    for (int i = 0; i < 8; ++i)
        many.push_back (makeFx (c));
    std::vector<Stereo> outs (many.size(), in);
    // Interleave the instances block by block, as a host with eight inserts would.
    for (size_t pos = 0; pos < n; pos += 256)
        for (size_t k = 0; k < many.size(); ++k)
        {
            const int len = static_cast<int> (std::min<size_t> (256, n - pos));
            many[k]->process (outs[k].l.data() + pos, outs[k].r.data() + pos, len, nullptr, nullptr, 120.0);
        }
    for (const auto& o : outs)
        CHECK (maxDiff (o.l, expected.l, 0, 0, n) < kNull90);
}

TEST_CASE ("Mr. Soother CPU benchmark", "[.perf][soother-perf]")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    const size_t seconds = 10;
    const size_t total = static_cast<size_t> (sr) * seconds;
    const auto base = program (total, sr, 601u, 0.2);

    struct Scenario { const char* name; int quality; int phase; int lowLatency; };
    const Scenario scenarios[] {
        { "Normal, Minimum", 0, 0, 0 }, { "High, Minimum", 1, 0, 0 }, { "Ultra, Minimum", 2, 0, 0 },
        { "Normal, Linear", 0, 1, 0 }, { "Ultra, Linear", 2, 1, 0 }, { "Low-latency tracking", 0, 0, 1 } };

    for (const int instances : { 1, 8 })
    {
        for (const auto& s : scenarios)
        {
            std::vector<FxPtr> fxs;
            for (int i = 0; i < instances; ++i)
            {
                Cfg c;
                c.depth = 70.0f; c.quality = static_cast<float> (s.quality); c.phase = static_cast<float> (s.phase); c.lowLatency = static_cast<float> (s.lowLatency);
                fxs.push_back (makeFx (c, sr, block));
                setBand (*fxs.back(), 0, soo::Shape::bell, 4800.0f, 5.0f, 3.0f);
                setBand (*fxs.back(), 1, soo::Shape::bell, 7200.0f, 3.0f, 4.0f);
            }
            std::vector<Stereo> bufs (fxs.size(), base);
            auto pass = [&]
            {
                for (size_t pos = 0; pos < total; pos += block)
                    for (size_t k = 0; k < fxs.size(); ++k)
                    {
                        const int len = static_cast<int> (std::min<size_t> (block, total - pos));
                        fxs[k]->process (bufs[k].l.data() + pos, bufs[k].r.data() + pos, len, nullptr, nullptr, 120.0);
                    }
            };
            pass();   // warm-up
            for (auto& b : bufs)
                b = base;
            const auto t0 = std::chrono::steady_clock::now();
            pass();
            const auto t1 = std::chrono::steady_clock::now();
            const double wall = std::chrono::duration<double> (t1 - t0).count();
            const double cpuPercent = 100.0 * wall / static_cast<double> (seconds);
            std::printf ("[soother-perf] %-24s x%d  %7.2f %% CPU of one core at 48 kHz stereo, block %d\n", s.name, instances, cpuPercent, block);
            INFO (s.name << " x" << instances << ": " << cpuPercent << " % CPU");
            REQUIRE (allFinite (bufs[0].l));
            CHECK (cpuPercent < 100.0);
        }
    }
}
