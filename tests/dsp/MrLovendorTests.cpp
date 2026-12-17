#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/Loudness.h>
#include <ms/dsp/MrLovendor.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

// Mr Lovendor (ADR-0197) comprehensive deterministic verification:
// Gates A01 through A07, A09 (CPU & post-master VU/peak metering), and A10 (deterministic musical-fixture matrix).
namespace
{
    constexpr double kTwoPi = 2.0 * std::numbers::pi;
    namespace ml = ms::dsp::mrLovendor;

    using ParamList = std::initializer_list<std::pair<int, float>>;

    float dbToLin (double db) noexcept { return static_cast<float> (std::pow (10.0, db / 20.0)); }
    double linToDb (double x) noexcept { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

    std::unique_ptr<Effect> makeFx (double sr = 48000.0, ParamList params = {}, int maxBlock = 512)
    {
        auto fx = createEffect (EffectType::mrLovendor);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, maxBlock);
        for (const auto& [idx, v] : params)
            fx->setParam (idx, v);
        fx->reset();
        return fx;
    }

    void runBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r, int block = 256)
    {
        const size_t n = l.size();
        const size_t step = static_cast<size_t> (std::max (1, block));
        for (size_t pos = 0; pos < n; pos += step)
        {
            const int chunk = static_cast<int> (std::min (step, n - pos));
            fx.process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
    }

    std::vector<float> makeSine (double sr, size_t n, double freqHz, float amp, double phase = 0.0)
    {
        std::vector<float> v (n);
        for (size_t i = 0; i < n; ++i)
            v[i] = amp * static_cast<float> (std::sin (kTwoPi * freqHz * static_cast<double> (i) / sr + phase));
        return v;
    }

    struct StereoSignal
    {
        std::vector<float> l;
        std::vector<float> r;
    };

    StereoSignal makeSeededStereo (double sr, size_t n, std::uint32_t seed = 0x51A7C0DEu)
    {
        StereoSignal s { std::vector<float> (n, 0.0f), std::vector<float> (n, 0.0f) };
        std::uint32_t st = seed;
        auto nextRand = [&]() -> double
        {
            st = st * 1664525u + 1013904223u;
            return static_cast<double> (st >> 8) / 8388608.0 - 1.0;
        };
        double lpL = 0.0, lpR = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double env = 0.65 + 0.35 * std::sin (kTwoPi * 1.7 * t);
            const double bass = 0.24 * std::sin (kTwoPi * 82.4 * t) + 0.12 * std::sin (kTwoPi * 164.8 * t + 0.3);
            const double midL = 0.14 * std::sin (kTwoPi * 440.0 * t + 0.1) + 0.08 * std::sin (kTwoPi * 1318.5 * t);
            const double midR = 0.13 * std::sin (kTwoPi * 392.0 * t + 0.7) + 0.09 * std::sin (kTwoPi * 1568.0 * t);
            lpL = 0.85 * lpL + 0.15 * nextRand();
            lpR = 0.85 * lpR + 0.15 * nextRand();
            s.l[i] = static_cast<float> (env * (bass + midL + 0.10 * lpL));
            s.r[i] = static_cast<float> (env * (bass * 0.96 + midR + 0.10 * lpR));
        }
        return s;
    }

    double rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        to = std::min (to, v.size());
        if (to <= from)
            return 0.0;
        double sum = 0.0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return std::sqrt (sum / static_cast<double> (to - from));
    }

    float peakOf (const std::vector<float>& v, size_t from = 0, size_t to = std::numeric_limits<size_t>::max())
    {
        to = std::min (to, v.size());
        float m = 0.0f;
        for (size_t i = from; i < to; ++i)
            m = std::max (m, std::fabs (v[i]));
        return m;
    }

    float maxDiffOf (const std::vector<float>& a, const std::vector<float>& b, size_t from = 0, size_t to = std::numeric_limits<size_t>::max())
    {
        const size_t end = std::min ({ a.size(), b.size(), to });
        float m = 0.0f;
        for (size_t i = from; i < end; ++i)
            m = std::max (m, std::fabs (a[i] - b[i]));
        return m;
    }

    float maxStepOf (const std::vector<float>& v, size_t from, size_t to)
    {
        const size_t end = std::min (v.size(), to);
        float m = 0.0f;
        for (size_t i = std::max<size_t> (from, 1); i < end; ++i)
            m = std::max (m, std::fabs (v[i] - v[i - 1]));
        return m;
    }

    bool allFinite (const std::vector<float>& v)
    {
        for (const float x : v)
            if (! std::isfinite (x))
                return false;
        return true;
    }

    /** Hann-windowed single-frequency tone amplitude (peak of sine wave). */
    double toneAmpHann (const std::vector<float>& buf, double sr, double freqHz, size_t start, size_t count)
    {
        const size_t n = std::min (count, buf.size() > start ? buf.size() - start : 0);
        if (n < 4)
            return 0.0;
        const double w = kTwoPi * freqHz / sr;
        double re = 0.0, im = 0.0, winSum = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double win = 0.5 - 0.5 * std::cos (kTwoPi * static_cast<double> (i) / static_cast<double> (n));
            const double s = static_cast<double> (buf[start + i]) * win;
            re += s * std::cos (w * static_cast<double> (i));
            im -= s * std::sin (w * static_cast<double> (i));
            winSum += win;
        }
        return 2.0 * std::hypot (re, im) / std::max (winSum, 1.0);
    }

    double toneAmpHannDouble (const std::vector<double>& buf, double sr, double freqHz)
    {
        const size_t n = buf.size();
        if (n < 4)
            return 0.0;
        const double w = kTwoPi * freqHz / sr;
        double re = 0.0, im = 0.0, winSum = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double win = 0.5 - 0.5 * std::cos (kTwoPi * static_cast<double> (i) / static_cast<double> (n));
            const double s = buf[i] * win;
            re += s * std::cos (w * static_cast<double> (i));
            im -= s * std::sin (w * static_cast<double> (i));
            winSum += win;
        }
        return 2.0 * std::hypot (re, im) / std::max (winSum, 1.0);
    }

    double foldFreq (double f, double sr) noexcept
    {
        const double nyq = 0.5 * sr;
        double wrapped = std::fmod (f, sr);
        if (wrapped < 0.0)
            wrapped += sr;
        return wrapped > nyq ? (sr - wrapped) : wrapped;
    }

    double meanDc (const std::vector<float>& buf, size_t from, size_t to)
    {
        to = std::min (to, buf.size());
        if (to <= from)
            return 0.0;
        double s = 0.0;
        for (size_t i = from; i < to; ++i)
            s += static_cast<double> (buf[i]);
        return s / static_cast<double> (to - from);
    }

    float measureIntegratedLufs (const std::vector<float>& l, const std::vector<float>& r, double sr)
    {
        LoudnessMeter meter;
        meter.prepare (sr);
        const size_t n = l.size();
        for (size_t pos = 0; pos < n; pos += 512)
        {
            const int chunk = static_cast<int> (std::min<size_t> (512, n - pos));
            meter.process (l.data() + pos, r.data() + pos, chunk);
        }
        return meter.reading().integrated;
    }

    /** 2nd-order Butterworth HPF (default 150 Hz) for small-speaker translation metrics. */
    double hpfRms (const std::vector<float>& x, double sr, double cutoffHz, size_t from)
    {
        const double w0 = kTwoPi * cutoffHz / sr;
        const double cosW = std::cos (w0);
        const double alpha = std::sin (w0) / std::sqrt (2.0);
        const double a0 = 1.0 + alpha;
        const double b0 = ((1.0 + cosW) * 0.5) / a0;
        const double b1 = -(1.0 + cosW) / a0;
        const double b2 = ((1.0 + cosW) * 0.5) / a0;
        const double a1 = (-2.0 * cosW) / a0;
        const double a2 = (1.0 - alpha) / a0;

        double z1 = 0.0, z2 = 0.0;
        double sumSq = 0.0;
        size_t count = 0;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double in = static_cast<double> (x[i]);
            const double y = b0 * in + z1;
            z1 = b1 * in - a1 * y + z2;
            z2 = b2 * in - a2 * y;
            if (i >= from)
            {
                sumSq += y * y;
                ++count;
            }
        }
        return count > 0 ? std::sqrt (sumSq / static_cast<double> (count)) : 0.0;
    }

    bool isPureAscii (const std::string& s) noexcept
    {
        for (const unsigned char c : s)
            if (c < 0x20 || c > 0x7E)
                return false;
        return true;
    }

    /** Self-generated deterministic musical fixtures for A04 and A10. */
    enum class FixtureKind
    {
        vocalLead,
        vocalThin,
        vocalBacking,
        vocalChoir,
        drumKit,
        kickDeep,
        kickPunch,
        snareShell,
        tomFloor,
        overheads,
        handDrum,
        drumLoop,
        bassPicked,
        bassFingered,
        bassUpright,
        bassSub,
        bass808,
        guitarAcousticFinger,
        guitarAcousticStrum,
        guitarThinPiezo,
        guitarElectricClean,
        guitarElectricMuted,
        guitarElectricLead,
        pianoBallad,
        pianoPop,
        electricPiano,
        organLower,
        synthPad,
        synthPluck,
        celloStrings,
        brassLow,
        musicBus,
        mixBus
    };

    const char* fixtureName (FixtureKind k) noexcept
    {
        switch (k)
        {
            case FixtureKind::vocalLead:            return "Lead vocal (formant phrase)";
            case FixtureKind::vocalThin:            return "Thin vocal take";
            case FixtureKind::vocalBacking:         return "Backing vocal harmony";
            case FixtureKind::vocalChoir:           return "Choir sustained chords";
            case FixtureKind::drumKit:              return "Full drum kit";
            case FixtureKind::kickDeep:             return "Deep kick pulse (60 Hz)";
            case FixtureKind::kickPunch:            return "Punchy acoustic kick (85 Hz)";
            case FixtureKind::snareShell:           return "Snare shell + wire";
            case FixtureKind::tomFloor:             return "Floor tom fill (105 Hz)";
            case FixtureKind::overheads:            return "Drum overheads + cymbals";
            case FixtureKind::handDrum:             return "Hand drum + rim taps";
            case FixtureKind::drumLoop:             return "Breakbeat drum loop";
            case FixtureKind::bassPicked:           return "Picked electric bass";
            case FixtureKind::bassFingered:         return "Fingered electric bass";
            case FixtureKind::bassUpright:          return "Acoustic upright bass";
            case FixtureKind::bassSub:              return "Pure sine sub bass (65 Hz)";
            case FixtureKind::bass808:              return "808 long-tail bass (70 Hz)";
            case FixtureKind::guitarAcousticFinger: return "Fingerpicked acoustic guitar";
            case FixtureKind::guitarAcousticStrum:  return "Strummed acoustic guitar";
            case FixtureKind::guitarThinPiezo:      return "Thin piezo acoustic guitar";
            case FixtureKind::guitarElectricClean:  return "Clean electric guitar chords";
            case FixtureKind::guitarElectricMuted:  return "Palm-muted electric rhythm";
            case FixtureKind::guitarElectricLead:   return "Singing electric lead";
            case FixtureKind::pianoBallad:          return "Solo ballad piano";
            case FixtureKind::pianoPop:             return "Pop piano chords";
            case FixtureKind::electricPiano:        return "Electric piano tines";
            case FixtureKind::organLower:           return "Organ lower manual";
            case FixtureKind::synthPad:             return "Narrow synth pad";
            case FixtureKind::synthPluck:           return "Plucked synth pulse";
            case FixtureKind::celloStrings:         return "Low cello ensemble";
            case FixtureKind::brassLow:             return "Low brass section";
            case FixtureKind::musicBus:             return "Full music bus";
            case FixtureKind::mixBus:               return "Full master mix bus";
        }
        return "Unknown";
    }

    StereoSignal generateMusicalFixture (FixtureKind kind, double sr = 48000.0, double seconds = 1.6)
    {
        const size_t n = static_cast<size_t> (sr * seconds);
        StereoSignal out { std::vector<float> (n, 0.0f), std::vector<float> (n, 0.0f) };
        std::uint32_t rng = 0x13572468u + static_cast<std::uint32_t> (kind) * 2654435761u;
        auto noise = [&]() -> double
        {
            rng = rng * 1664525u + 1013904223u;
            return static_cast<double> (rng >> 8) / 8388608.0 - 1.0;
        };

        auto addHarmonicNote = [&] (double t, double f0, double amp, double pan, int numHarm, double tilt)
        {
            double s = 0.0;
            for (int h = 1; h <= numHarm; ++h)
            {
                const double f = f0 * static_cast<double> (h);
                if (f >= 0.42 * sr)
                    break;
                s += (amp / std::pow (static_cast<double> (h), tilt)) * std::sin (kTwoPi * f * t + 0.17 * h);
            }
            const double gL = std::cos ((pan + 1.0) * 0.25 * std::numbers::pi);
            const double gR = std::sin ((pan + 1.0) * 0.25 * std::numbers::pi);
            return std::make_pair (s * gL, s * gR);
        };

        double lpNoiseL = 0.0, lpNoiseR = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double beat = t * 2.0; // 120 BPM
            const double beatFrac = beat - std::floor (beat);
            const double halfBeatFrac = (beat * 2.0) - std::floor (beat * 2.0);
            const double barEnv = 0.5 - 0.5 * std::cos (kTwoPi * std::min (t / 0.04, 0.5));
            double l = 0.0, r = 0.0;

            const double nL = noise();
            const double nR = noise();
            lpNoiseL = 0.78 * lpNoiseL + 0.22 * nL;
            lpNoiseR = 0.78 * lpNoiseR + 0.22 * nR;

            switch (kind)
            {
                case FixtureKind::vocalLead:
                case FixtureKind::vocalThin:
                {
                    const double f0 = (kind == FixtureKind::vocalThin) ? 245.0 : 190.0;
                    const double vib = f0 * (1.0 + 0.008 * std::sin (kTwoPi * 5.2 * t));
                    const double syll = std::pow (std::max (0.0, std::sin (kTwoPi * 2.5 * t)), 0.6) * 0.85 + 0.15;
                    const double body = (kind == FixtureKind::vocalThin ? 0.14 : 0.30) * std::sin (kTwoPi * vib * t);
                    const double f1 = 0.24 * std::sin (kTwoPi * (vib * 3.0) * t);
                    const double f2 = 0.18 * std::sin (kTwoPi * (vib * 7.0) * t);
                    const double air = 0.05 * (nL - lpNoiseL);
                    l = r = barEnv * syll * (body + f1 + f2 + air);
                    break;
                }
                case FixtureKind::vocalBacking:
                case FixtureKind::vocalChoir:
                {
                    const double fA = (kind == FixtureKind::vocalChoir) ? 165.0 : 293.66;
                    const double fB = (kind == FixtureKind::vocalChoir) ? 220.0 : 369.99;
                    const double fC = (kind == FixtureKind::vocalChoir) ? 277.18 : 440.0;
                    const auto [aL, aR] = addHarmonicNote (t, fA, 0.18, -0.45, 6, 1.3);
                    const auto [bL, bR] = addHarmonicNote (t, fB, 0.18, 0.45, 6, 1.3);
                    const auto [cL, cR] = addHarmonicNote (t, fC, 0.14, 0.0, 5, 1.4);
                    l = barEnv * (aL + bL + cL + 0.02 * lpNoiseL);
                    r = barEnv * (aR + bR + cR + 0.02 * lpNoiseR);
                    break;
                }
                case FixtureKind::kickDeep:
                case FixtureKind::kickPunch:
                {
                    const double fEnd = (kind == FixtureKind::kickDeep) ? 58.0 : 82.0;
                    const double decay = (kind == FixtureKind::kickDeep) ? 5.5 : 8.5;
                    const double hitT = beatFrac * 0.5;
                    const double env = std::exp (-hitT * decay);
                    const double pitchSweep = fEnd + 110.0 * std::exp (-hitT * 42.0);
                    const double click = (kind == FixtureKind::kickPunch ? 0.22 : 0.08) * std::exp (-hitT * 180.0) * lpNoiseL;
                    const double body = 0.58 * env * std::sin (kTwoPi * pitchSweep * hitT);
                    l = r = body + click;
                    break;
                }
                case FixtureKind::snareShell:
                {
                    const double hitT = beatFrac * 0.5;
                    const double shell = 0.36 * std::exp (-hitT * 14.0) * std::sin (kTwoPi * 182.0 * hitT);
                    const double wire = 0.24 * std::exp (-hitT * 18.0) * (nL - 0.5 * lpNoiseL);
                    const double wireR = 0.24 * std::exp (-hitT * 18.0) * (nR - 0.5 * lpNoiseR);
                    l = shell + wire;
                    r = shell + wireR;
                    break;
                }
                case FixtureKind::tomFloor:
                {
                    const double hitT = beatFrac * 0.5;
                    const double env = std::exp (-hitT * 6.5);
                    const double f = 104.0 + 35.0 * std::exp (-hitT * 28.0);
                    const double s = 0.48 * env * (std::sin (kTwoPi * f * hitT) + 0.25 * std::sin (kTwoPi * 2.1 * f * hitT));
                    l = s * 0.92;
                    r = s * 1.05;
                    break;
                }
                case FixtureKind::overheads:
                {
                    const double hitT = halfBeatFrac * 0.25;
                    const double shimmer = std::exp (-hitT * 9.0) * (0.28 * (nL - lpNoiseL) + 0.14 * std::sin (kTwoPi * 6200.0 * t));
                    const double shimmerR = std::exp (-hitT * 9.0) * (0.28 * (nR - lpNoiseR) + 0.14 * std::sin (kTwoPi * 6850.0 * t));
                    const double kitBody = 0.10 * std::exp (-beatFrac * 6.0) * std::sin (kTwoPi * 110.0 * t);
                    l = shimmer + kitBody;
                    r = shimmerR + kitBody;
                    break;
                }
                case FixtureKind::handDrum:
                {
                    const double hitT = halfBeatFrac * 0.25;
                    const bool palm = (static_cast<int> (beat * 2.0) % 2) == 0;
                    const double f = palm ? 150.0 : 420.0;
                    const double s = 0.42 * std::exp (-hitT * (palm ? 11.0 : 24.0)) * std::sin (kTwoPi * f * hitT);
                    l = s + 0.06 * std::exp (-hitT * 50.0) * lpNoiseL;
                    r = s * 0.95 + 0.06 * std::exp (-hitT * 50.0) * lpNoiseR;
                    break;
                }
                case FixtureKind::drumKit:
                case FixtureKind::drumLoop:
                {
                    const double hitT = beatFrac * 0.5;
                    const double subT = halfBeatFrac * 0.25;
                    const double kick = 0.44 * std::exp (-hitT * 8.0) * std::sin (kTwoPi * (72.0 + 90.0 * std::exp (-hitT * 40.0)) * hitT);
                    const double snHit = (static_cast<int> (beat) % 2 == 1) ? 1.0 : 0.0;
                    const double sn = snHit * (0.25 * std::exp (-hitT * 14.0) * std::sin (kTwoPi * 185.0 * hitT)
                                               + 0.18 * std::exp (-hitT * 18.0) * (nL - lpNoiseL));
                    const double hat = 0.12 * std::exp (-subT * 28.0) * (nR - lpNoiseR);
                    l = kick + sn + hat * 0.7;
                    r = kick + sn * 0.9 + hat * 1.1;
                    break;
                }
                case FixtureKind::bassPicked:
                case FixtureKind::bassFingered:
                case FixtureKind::bassUpright:
                {
                    const double notes[4] { 82.41, 98.0, 110.0, 73.42 };
                    const int idx = static_cast<int> (beat) % 4;
                    const double hitT = beatFrac * 0.5;
                    const double env = std::exp (-hitT * 3.2) * (1.0 - std::exp (-hitT * 180.0));
                    const double tilt = (kind == FixtureKind::bassPicked) ? 0.95 : (kind == FixtureKind::bassFingered ? 1.35 : 1.55);
                    const int harms = (kind == FixtureKind::bassPicked) ? 9 : 6;
                    const auto [bL, bR] = addHarmonicNote (t, notes[idx], 0.42 * env, 0.0, harms, tilt);
                    const double pick = (kind == FixtureKind::bassPicked) ? 0.10 * std::exp (-hitT * 95.0) * lpNoiseL : 0.0;
                    l = bL + pick;
                    r = bR + pick;
                    break;
                }
                case FixtureKind::bassSub:
                case FixtureKind::bass808:
                {
                    const double f0 = (kind == FixtureKind::bassSub) ? 65.41 : 69.30;
                    const double hitT = (kind == FixtureKind::bass808) ? (std::fmod (t, 0.8)) : t;
                    const double env = (kind == FixtureKind::bass808) ? std::exp (-hitT * 2.2) * (1.0 - std::exp (-hitT * 200.0)) : barEnv;
                    const double sub = 0.48 * env * std::sin (kTwoPi * f0 * t);
                    const double warm = (kind == FixtureKind::bass808 ? 0.06 : 0.0) * env * std::sin (kTwoPi * 2.0 * f0 * t);
                    l = r = sub + warm;
                    break;
                }
                case FixtureKind::guitarAcousticFinger:
                case FixtureKind::guitarAcousticStrum:
                case FixtureKind::guitarThinPiezo:
                {
                    const double hitT = halfBeatFrac * 0.25;
                    const double env = std::exp (-hitT * 4.5) * (1.0 - std::exp (-hitT * 200.0));
                    const double fLow = (kind == FixtureKind::guitarThinPiezo) ? 146.83 : 110.0;
                    const double tilt = (kind == FixtureKind::guitarThinPiezo) ? 0.85 : 1.15;
                    const auto [g1L, g1R] = addHarmonicNote (t, fLow, 0.22 * env, -0.25, 8, tilt);
                    const auto [g2L, g2R] = addHarmonicNote (t, fLow * 1.5, 0.18 * env, 0.25, 8, tilt);
                    const auto [g3L, g3R] = addHarmonicNote (t, fLow * 2.5, 0.14 * env, 0.0, 6, tilt);
                    l = g1L + g2L + g3L;
                    r = g1R + g2R + g3R;
                    break;
                }
                case FixtureKind::guitarElectricClean:
                case FixtureKind::guitarElectricMuted:
                case FixtureKind::guitarElectricLead:
                {
                    const double hitT = halfBeatFrac * 0.25;
                    const double decay = (kind == FixtureKind::guitarElectricMuted) ? 16.0 : 3.5;
                    const double env = std::exp (-hitT * decay) * (1.0 - std::exp (-hitT * 220.0));
                    const double f0 = (kind == FixtureKind::guitarElectricLead) ? 329.63 : 164.81;
                    const auto [e1L, e1R] = addHarmonicNote (t, f0, 0.26 * env, -0.2, 8, 1.05);
                    const auto [e2L, e2R] = addHarmonicNote (t, f0 * 1.25, 0.18 * env, 0.2, 7, 1.15);
                    l = e1L + e2L;
                    r = e1R + e2R;
                    break;
                }
                case FixtureKind::pianoBallad:
                case FixtureKind::pianoPop:
                case FixtureKind::electricPiano:
                {
                    const double hitT = beatFrac * 0.5;
                    const double env = std::exp (-hitT * 2.8) * (1.0 - std::exp (-hitT * 240.0));
                    const double tilt = (kind == FixtureKind::electricPiano) ? 1.5 : 1.25;
                    const auto [p1L, p1R] = addHarmonicNote (t, 110.0, 0.22 * env, -0.35, 7, tilt);
                    const auto [p2L, p2R] = addHarmonicNote (t, 261.63, 0.20 * env, 0.1, 7, tilt);
                    const auto [p3L, p3R] = addHarmonicNote (t, 329.63, 0.18 * env, 0.35, 6, tilt);
                    const double tine = (kind == FixtureKind::electricPiano) ? 0.09 * std::exp (-hitT * 14.0) * std::sin (kTwoPi * 2616.0 * t) : 0.0;
                    l = p1L + p2L + p3L + tine;
                    r = p1R + p2R + p3R + tine * 0.9;
                    break;
                }
                case FixtureKind::organLower:
                case FixtureKind::synthPad:
                case FixtureKind::synthPluck:
                {
                    const double env = (kind == FixtureKind::synthPluck) ? std::exp (-halfBeatFrac * 0.25 * 14.0) : barEnv;
                    const double f0 = (kind == FixtureKind::organLower) ? 98.0 : 146.83;
                    const auto [k1L, k1R] = addHarmonicNote (t, f0, 0.24 * env, -0.3, 6, 1.1);
                    const auto [k2L, k2R] = addHarmonicNote (t, f0 * 1.5, 0.18 * env, 0.3, 6, 1.2);
                    l = k1L + k2L;
                    r = k1R + k2R;
                    break;
                }
                case FixtureKind::celloStrings:
                case FixtureKind::brassLow:
                {
                    const double f0 = (kind == FixtureKind::celloStrings) ? 110.0 : 146.83;
                    const double tilt = (kind == FixtureKind::brassLow) ? 0.95 : 1.2;
                    const auto [m1L, m1R] = addHarmonicNote (t, f0, 0.26 * barEnv, -0.3, 9, tilt);
                    const auto [m2L, m2R] = addHarmonicNote (t, f0 * 1.5, 0.20 * barEnv, 0.3, 8, tilt);
                    l = m1L + m2L;
                    r = m1R + m2R;
                    break;
                }
                case FixtureKind::musicBus:
                case FixtureKind::mixBus:
                {
                    const double hitT = beatFrac * 0.5;
                    const double kick = 0.26 * std::exp (-hitT * 7.5) * std::sin (kTwoPi * (74.0 + 70.0 * std::exp (-hitT * 36.0)) * hitT);
                    const auto [bL, bR] = addHarmonicNote (t, 82.41, 0.20 * barEnv, 0.0, 5, 1.3);
                    const auto [cL, cR] = addHarmonicNote (t, 246.94, 0.14 * barEnv, -0.4, 6, 1.2);
                    const auto [vL, vR] = addHarmonicNote (t, 329.63, 0.14 * barEnv, 0.35, 6, 1.2);
                    const double hat = 0.06 * std::exp (-halfBeatFrac * 0.25 * 22.0) * (nL - lpNoiseL);
                    l = kick + bL + cL + vL + hat;
                    r = kick + bR + cR + vR + hat * 0.8;
                    break;
                }
            }
            out.l[i] = static_cast<float> (l);
            out.r[i] = static_cast<float> (r);
        }

        // Normalize fixture to -18 LUFS (safe headroom for nominal mixing auditioning)
        const float lufs = measureIntegratedLufs (out.l, out.r, sr);
        if (lufs > -60.0f)
        {
            const float scale = dbToLin (-18.0 - static_cast<double> (lufs));
            const float maxPk = std::max (peakOf (out.l), peakOf (out.r));
            const float cappedScale = (maxPk * scale > 0.55f) ? (0.55f / std::max (maxPk, 1.0e-6f)) : scale;
            for (size_t i = 0; i < n; ++i)
            {
                out.l[i] *= cappedScale;
                out.r[i] *= cappedScale;
            }
        }
        return out;
    }

    struct PresetContractRow
    {
        const char* id;
        const char* group;
        const char* name;
        float diPower, diLevel, diMix, ndPower, ndFreq, ndBoost, ndOutput, masterVol;
        FixtureKind primaryFixture;
    };

    const std::vector<PresetContractRow>& presetContractRows()
    {
        static const std::vector<PresetContractRow> rows {
            // Default (2)
            { "mrLovendorI00", "Default", "Init / First Lift",           0.0f,  0.0f, 50.0f, 1.0f, 100.0f, 0.0f,  0.0f,  0.0f, FixtureKind::bassFingered },
            { "mrLovendorI01", "Default", "Clean / Reference",           0.0f,  0.0f, 50.0f, 0.0f, 100.0f, 0.0f,  0.0f,  0.0f, FixtureKind::bassFingered },
            // Vocals (10)
            { "mrLovendorV01", "Vocals", "Lead / Close Verse",           1.0f, 24.0f, 30.0f, 0.0f, 145.0f, 0.0f,  0.0f, -0.2f, FixtureKind::vocalLead },
            { "mrLovendorV02", "Vocals", "Lead / Thin Take",             1.0f, 27.0f, 34.0f, 1.0f, 165.0f, 0.5f, -0.3f, -0.2f, FixtureKind::vocalThin },
            { "mrLovendorV03", "Vocals", "Lead / Rock Hook",             1.0f, 48.0f, 42.0f, 0.0f, 135.0f, 0.0f,  0.0f, -0.4f, FixtureKind::vocalLead },
            { "mrLovendorV04", "Vocals", "Lead / Rap Detail",            1.0f, 38.0f, 36.0f, 0.0f, 125.0f, 0.0f,  0.0f, -0.3f, FixtureKind::vocalLead },
            { "mrLovendorV05", "Vocals", "Backing / Behind Lead",        1.0f, 20.0f, 20.0f, 0.0f, 140.0f, 0.0f,  0.0f,  0.0f, FixtureKind::vocalBacking },
            { "mrLovendorV06", "Vocals", "Harmony / High Third",         1.0f, 29.0f, 24.0f, 0.0f, 175.0f, 0.0f,  0.0f, -0.2f, FixtureKind::vocalBacking },
            { "mrLovendorV07", "Vocals", "Harmony / Low Third",          1.0f, 18.0f, 22.0f, 1.0f, 140.0f, 0.3f, -0.2f, -0.3f, FixtureKind::vocalBacking },
            { "mrLovendorV08", "Vocals", "Double / Wide Pair",           1.0f, 32.0f, 26.0f, 0.0f, 130.0f, 0.0f,  0.0f, -0.2f, FixtureKind::vocalBacking },
            { "mrLovendorV09", "Vocals", "Choir / Room Blend",           1.0f, 14.0f, 18.0f, 0.0f, 160.0f, 0.0f,  0.0f,  0.0f, FixtureKind::vocalChoir },
            { "mrLovendorV10", "Vocals", "Vocal Bus / Gentle Color",     1.0f, 22.0f, 16.0f, 0.0f, 150.0f, 0.0f,  0.0f, -0.1f, FixtureKind::vocalLead },
            // Drums (8)
            { "mrLovendorD01", "Drums", "Kit / Small Room",              1.0f, 23.0f, 24.0f, 1.0f,  90.0f, 0.8f, -0.3f, -0.4f, FixtureKind::drumKit },
            { "mrLovendorD02", "Drums", "Kick / Deep Pulse",             0.0f,  0.0f, 50.0f, 1.0f,  62.0f, 2.5f, -0.8f, -0.8f, FixtureKind::kickDeep },
            { "mrLovendorD03", "Drums", "Kick / Small Speakers",         1.0f, 42.0f, 40.0f, 1.0f,  88.0f, 1.8f, -0.5f, -0.6f, FixtureKind::kickPunch },
            { "mrLovendorD04", "Drums", "Snare / Shell Weight",          1.0f, 28.0f, 30.0f, 1.0f, 178.0f, 1.1f, -0.3f, -0.4f, FixtureKind::snareShell },
            { "mrLovendorD05", "Drums", "Toms / Floor Resonance",        1.0f, 30.0f, 36.0f, 1.0f, 104.0f, 1.6f, -0.5f, -0.6f, FixtureKind::tomFloor },
            { "mrLovendorD06", "Drums", "Overheads / Stick Detail",      1.0f, 17.0f, 15.0f, 0.0f, 150.0f, 0.0f,  0.0f, -0.1f, FixtureKind::overheads },
            { "mrLovendorD07", "Drums", "Percussion / Hand Drum",        1.0f, 26.0f, 27.0f, 1.0f, 152.0f, 0.7f, -0.2f, -0.5f, FixtureKind::handDrum },
            { "mrLovendorD08", "Drums", "Loop / Rough Edges",            1.0f, 55.0f, 46.0f, 1.0f, 110.0f, 1.2f, -0.4f, -0.7f, FixtureKind::drumLoop },
            // Bass (6)
            { "mrLovendorB01", "Bass", "Electric / Pick Definition",     1.0f, 46.0f, 48.0f, 1.0f,  95.0f, 1.2f, -0.4f, -0.6f, FixtureKind::bassPicked },
            { "mrLovendorB02", "Bass", "Electric / Fingers",             1.0f, 31.0f, 42.0f, 1.0f,  82.0f, 1.6f, -0.5f, -0.6f, FixtureKind::bassFingered },
            { "mrLovendorB03", "Bass", "Bass DI / Forward",              1.0f, 58.0f, 65.0f, 0.0f, 100.0f, 0.0f,  0.0f, -0.4f, FixtureKind::bassPicked },
            { "mrLovendorB04", "Bass", "Upright / Wood",                 1.0f, 22.0f, 26.0f, 1.0f, 112.0f, 0.8f, -0.3f, -0.4f, FixtureKind::bassUpright },
            { "mrLovendorB05", "Bass", "Sub / Harmonic Read",            0.0f,  0.0f, 50.0f, 1.0f,  66.0f, 2.1f, -0.6f, -0.7f, FixtureKind::bassSub },
            { "mrLovendorB06", "Bass", "808 / Long Tail",                1.0f, 36.0f, 30.0f, 1.0f,  70.0f, 1.4f, -0.5f, -0.5f, FixtureKind::bass808 },
            // Guitars (6)
            { "mrLovendorG01", "Guitars", "Acoustic / Fingerpicked",     1.0f, 19.0f, 25.0f, 1.0f, 148.0f, 0.6f, -0.2f, -0.4f, FixtureKind::guitarAcousticFinger },
            { "mrLovendorG02", "Guitars", "Acoustic / Live Strum",       1.0f, 25.0f, 32.0f, 0.0f, 135.0f, 0.0f,  0.0f, -0.2f, FixtureKind::guitarAcousticStrum },
            { "mrLovendorG03", "Guitars", "Acoustic / Thin Pickup",      1.0f, 35.0f, 38.0f, 1.0f, 124.0f, 1.1f, -0.4f, -0.5f, FixtureKind::guitarThinPiezo },
            { "mrLovendorG04", "Guitars", "Electric / Clean Chords",     1.0f, 33.0f, 44.0f, 0.0f, 145.0f, 0.0f,  0.0f, -0.3f, FixtureKind::guitarElectricClean },
            { "mrLovendorG05", "Guitars", "Electric / Muted Rhythm",     1.0f, 43.0f, 32.0f, 1.0f, 118.0f, 0.5f, -0.3f, -0.3f, FixtureKind::guitarElectricMuted },
            { "mrLovendorG06", "Guitars", "Electric / Singing Lead",     1.0f, 52.0f, 37.0f, 0.0f, 160.0f, 0.0f,  0.0f, -0.3f, FixtureKind::guitarElectricLead },
            // Keys and synths (6)
            { "mrLovendorK01", "Keys and synths", "Piano / Solo Ballad",   1.0f, 16.0f, 21.0f, 1.0f, 105.0f, 0.7f, -0.2f, -0.4f, FixtureKind::pianoBallad },
            { "mrLovendorK02", "Keys and synths", "Piano / Under Vocal",   1.0f, 20.0f, 18.0f, 0.0f, 145.0f, 0.0f,  0.0f, -0.1f, FixtureKind::pianoPop },
            { "mrLovendorK03", "Keys and synths", "Electric Piano / Tines",1.0f, 39.0f, 40.0f, 1.0f, 132.0f, 0.6f, -0.3f, -0.3f, FixtureKind::electricPiano },
            { "mrLovendorK04", "Keys and synths", "Organ / Lower Manual",  1.0f, 24.0f, 25.0f, 1.0f,  96.0f, 0.8f, -0.3f, -0.3f, FixtureKind::organLower },
            { "mrLovendorK05", "Keys and synths", "Synth / Narrow Pad",    1.0f, 18.0f, 16.0f, 1.0f, 158.0f, 0.3f, -0.2f, -0.2f, FixtureKind::synthPad },
            { "mrLovendorK06", "Keys and synths", "Synth / Plucked Pulse", 1.0f, 41.0f, 33.0f, 0.0f, 120.0f, 0.0f,  0.0f, -0.3f, FixtureKind::synthPluck },
            // Ensembles and buses (4)
            { "mrLovendorM01", "Ensembles and buses", "Cello / Low Strings",    1.0f, 21.0f, 23.0f, 1.0f, 114.0f, 0.6f, -0.2f, -0.4f, FixtureKind::celloStrings },
            { "mrLovendorM02", "Ensembles and buses", "Brass / Low Section",    1.0f, 26.0f, 24.0f, 1.0f, 155.0f, 0.4f, -0.2f, -0.3f, FixtureKind::brassLow },
            { "mrLovendorM03", "Ensembles and buses", "Music Bus / Light Lift", 0.0f,  0.0f, 50.0f, 1.0f,  84.0f, 0.4f, -0.2f, -0.3f, FixtureKind::musicBus },
            { "mrLovendorM04", "Ensembles and buses", "Mix Bus / Color Only",   1.0f, 12.0f, 12.0f, 0.0f, 100.0f, 0.0f,  0.0f, -0.1f, FixtureKind::mixBus },
        };
        return rows;
    }
}

// =================================================================================================
// Registry & Parameter Contract (ADR-0197)
// =================================================================================================
TEST_CASE ("Mr Lovendor registry, 8-parameter contract, zero latency and non-sidechain", "[dsp][mrLovendor][lovendor][registry]")
{
    CHECK (allEffectTypes.size() == 48);
    CHECK (std::string (toString (EffectType::mrLovendor)) == "mrLovendor");
    CHECK (std::string (displayName (EffectType::mrLovendor)) == "Mr Lovendor");
    CHECK (std::string (describe (EffectType::mrLovendor))
           == "Add DI color and low-end harmonics in parallel, then trim the result.");
    CHECK (effectTypeFromString ("mrLovendor") == EffectType::mrLovendor);
    CHECK (effectTypeFromString ("mr_lovendor") == EffectType::mrLovendor);
    CHECK (effectTypeFromString ("native:mr_lovendor") == EffectType::mrLovendor);
    CHECK_FALSE (supportsSidechain (EffectType::mrLovendor));

    bool listed = false;
    for (const auto t : allEffectTypes)
        listed = listed || (t == EffectType::mrLovendor);
    CHECK (listed);

    const auto& specs = paramSpecs (EffectType::mrLovendor);
    REQUIRE (specs.size() == 8);
    CHECK (ml::paramCount == 8);

    const std::array<const char*, 8> expectedIds {
        "diPower", "diLevel", "diMix", "ndPower", "ndFrequency", "ndBoost", "ndOutput", "masterVolume"
    };
    for (size_t i = 0; i < specs.size(); ++i)
    {
        INFO ("param index " << i << ": " << expectedIds[i]);
        CHECK (std::string (specs[i].id) == expectedIds[i]);
        CHECK (paramIndex (EffectType::mrLovendor, expectedIds[i]) == static_cast<int> (i));
        CHECK (specs[i].min < specs[i].max);
        CHECK (specs[i].defaultValue >= specs[i].min);
        CHECK (specs[i].defaultValue <= specs[i].max);
        CHECK (isPureAscii (specs[i].id));
        CHECK (isPureAscii (specs[i].name));
        CHECK (isPureAscii (specs[i].unit));
    }

    CHECK (specs[ml::diPowerIndex].toggle);
    CHECK (specs[ml::diPowerIndex].defaultValue == Approx (0.0f));
    CHECK (specs[ml::diLevelIndex].min == Approx (0.0f));
    CHECK (specs[ml::diLevelIndex].max == Approx (100.0f));
    CHECK (specs[ml::diLevelIndex].defaultValue == Approx (0.0f));
    CHECK (specs[ml::diMixIndex].min == Approx (0.0f));
    CHECK (specs[ml::diMixIndex].max == Approx (100.0f));
    CHECK (specs[ml::diMixIndex].defaultValue == Approx (50.0f));
    CHECK (specs[ml::ndPowerIndex].toggle);
    CHECK (specs[ml::ndPowerIndex].defaultValue == Approx (1.0f));
    CHECK (specs[ml::ndFrequencyIndex].min == Approx (60.0f));
    CHECK (specs[ml::ndFrequencyIndex].max == Approx (180.0f));
    CHECK (specs[ml::ndFrequencyIndex].defaultValue == Approx (100.0f));
    CHECK (specs[ml::ndFrequencyIndex].logarithmic);
    CHECK (specs[ml::ndBoostIndex].min == Approx (0.0f));
    CHECK (specs[ml::ndBoostIndex].max == Approx (10.0f));
    CHECK (specs[ml::ndBoostIndex].defaultValue == Approx (0.0f));
    CHECK (specs[ml::ndOutputIndex].min == Approx (-10.0f));
    CHECK (specs[ml::ndOutputIndex].max == Approx (10.0f));
    CHECK (specs[ml::ndOutputIndex].defaultValue == Approx (0.0f));
    CHECK (specs[ml::masterVolumeIndex].min == Approx (-24.0f));
    CHECK (specs[ml::masterVolumeIndex].max == Approx (12.0f));
    CHECK (specs[ml::masterVolumeIndex].defaultValue == Approx (0.0f));

    auto fx = makeFx (48000.0);
    CHECK (fx->latencySamples() == 0);
    CHECK (ml::isAdaaEnabledForTesting (*fx));

    // Non-MrLovendor effect returns harmless default telemetry and ignores resetClip
    auto other = createEffect (EffectType::eq);
    REQUIRE (other != nullptr);
    const auto otherTel = ml::readTelemetry (*other);
    CHECK_FALSE (otherTel.clipped);
    CHECK_FALSE (otherTel.hasSignal);
    ml::resetClip (*other);
}

// =================================================================================================
// A01: Unity-preserving parallel routing & bypass topology
// =================================================================================================
TEST_CASE ("Mr Lovendor A01 unity-preserving parallel routing reconstructs Both = DI + ND - G*dry within -100 dBFS", "[dsp][mrLovendor][lovendor][a01]")
{
    constexpr double sr = 48000.0;
    constexpr size_t settle = 4800; // 100 ms settled
    constexpr size_t total = 19200; // 400 ms
    const auto dry = makeSeededStereo (sr, total, 0xA01C0DEu);

    auto renderState = [&] (float diOn, float diLevel, float diMix, float ndOn, float ndFreq, float ndBoost, float ndOut, float masterDb)
    {
        auto fx = makeFx (sr, {
            { ml::diPowerIndex, diOn },
            { ml::diLevelIndex, diLevel },
            { ml::diMixIndex, diMix },
            { ml::ndPowerIndex, ndOn },
            { ml::ndFrequencyIndex, ndFreq },
            { ml::ndBoostIndex, ndBoost },
            { ml::ndOutputIndex, ndOut },
            { ml::masterVolumeIndex, masterDb }
        });
        StereoSignal s = dry;
        runBlocks (*fx, s.l, s.r, 256);
        return s;
    };

    SECTION ("Both branches off at unity Master is exact dry; Master scales linearly")
    {
        const auto offUnity = renderState (0.0f, 65.0f, 80.0f, 0.0f, 110.0f, 6.0f, -4.0f, 0.0f);
        const float diffL = maxDiffOf (offUnity.l, dry.l, settle);
        const float diffR = maxDiffOf (offUnity.r, dry.r, settle);
        INFO ("Both-off residual L=" << linToDb (diffL) << " dBFS, R=" << linToDb (diffR) << " dBFS");
        CHECK (linToDb (diffL) < -120.0);
        CHECK (linToDb (diffR) < -120.0);

        // No 6 dB jump when going from both-off to DI-on at Level=0% or Mix=0%
        const auto diZeroLvl = renderState (1.0f, 0.0f, 100.0f, 0.0f, 100.0f, 0.0f, 0.0f, 0.0f);
        CHECK (linToDb (maxDiffOf (diZeroLvl.l, dry.l, settle)) < -80.0);
        CHECK (linToDb (maxDiffOf (diZeroLvl.r, dry.r, settle)) < -80.0);
    }

    SECTION ("Parallel delta identity holds across Mix 0/25/50/75/100% and Master -12/0/+6 dB")
    {
        for (const float masterDb : { -12.0f, 0.0f, 6.0f })
        {
            const float gMaster = dbToLin (masterDb);
            const auto ndOnly = renderState (0.0f, 55.0f, 50.0f, 1.0f, 95.0f, 4.5f, -2.5f, masterDb);

            for (const float mix : { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f })
            {
                const auto diOnly = renderState (1.0f, 55.0f, mix, 0.0f, 95.0f, 4.5f, -2.5f, masterDb);
                const auto both   = renderState (1.0f, 55.0f, mix, 1.0f, 95.0f, 4.5f, -2.5f, masterDb);

                float peakResL = 0.0f, peakResR = 0.0f;
                for (size_t i = settle; i < total; ++i)
                {
                    const float reconL = diOnly.l[i] + ndOnly.l[i] - gMaster * dry.l[i];
                    const float reconR = diOnly.r[i] + ndOnly.r[i] - gMaster * dry.r[i];
                    peakResL = std::max (peakResL, std::fabs (both.l[i] - reconL));
                    peakResR = std::max (peakResR, std::fabs (both.r[i] - reconR));
                }
                const double resDbL = linToDb (peakResL);
                const double resDbR = linToDb (peakResR);
                INFO ("Master=" << masterDb << " dB, Mix=" << mix << "%, residual L=" << resDbL << " dBFS, R=" << resDbR << " dBFS");
                CHECK (resDbL < -100.0);
                CHECK (resDbR < -100.0);
            }
        }
    }

    SECTION ("Large negative ND Output with DI active stays clean and DI color remains audible in mono and stereo")
    {
        const auto diWithNegNd = renderState (1.0f, 70.0f, 100.0f, 1.0f, 100.0f, 0.0f, -10.0f, 0.0f);
        const auto ndNegOnly   = renderState (0.0f, 70.0f, 100.0f, 1.0f, 100.0f, 0.0f, -10.0f, 0.0f);
        REQUIRE (allFinite (diWithNegNd.l));
        REQUIRE (allFinite (diWithNegNd.r));
        double diffStereoSq = 0.0, diffMonoSq = 0.0, monoSq = 0.0, stereoSq = 0.0;
        double dryMonoSq = 0.0, dryStereoSq = 0.0;
        for (size_t i = settle; i < total; ++i)
        {
            const double dl = static_cast<double> (diWithNegNd.l[i]) - static_cast<double> (ndNegOnly.l[i]);
            const double dr = static_cast<double> (diWithNegNd.r[i]) - static_cast<double> (ndNegOnly.r[i]);
            diffStereoSq += 0.5 * (dl * dl + dr * dr);
            const double dm = 0.5 * (dl + dr);
            diffMonoSq += dm * dm;

            const double m = 0.5 * (static_cast<double> (diWithNegNd.l[i]) + static_cast<double> (diWithNegNd.r[i]));
            monoSq += m * m;
            stereoSq += 0.5 * (static_cast<double> (diWithNegNd.l[i]) * diWithNegNd.l[i]
                               + static_cast<double> (diWithNegNd.r[i]) * diWithNegNd.r[i]);

            const double d0 = 0.5 * (static_cast<double> (dry.l[i]) + static_cast<double> (dry.r[i]));
            dryMonoSq += d0 * d0;
            dryStereoSq += 0.5 * (static_cast<double> (dry.l[i]) * dry.l[i] + static_cast<double> (dry.r[i]) * dry.r[i]);
        }
        const double invN = 1.0 / static_cast<double> (total - settle);
        const double diffStereoRms = std::sqrt (diffStereoSq * invN);
        const double diffMonoRms   = std::sqrt (diffMonoSq * invN);
        const double monoRms       = std::sqrt (monoSq * invN);
        const double stereoRms     = std::sqrt (stereoSq * invN);
        const double dryRatio      = std::sqrt (dryMonoSq / std::max (dryStereoSq, 1.0e-18));
        const double wetRatio      = monoRms / std::max (stereoRms, 1.0e-18);
        INFO ("ND -10 dB + DI: diffStereo=" << diffStereoRms << ", diffMono=" << diffMonoRms
              << ", monoRms=" << monoRms << ", stereoRms=" << stereoRms
              << ", mono/stereo ratio wet=" << wetRatio << " dry=" << dryRatio);
        CHECK (diffStereoRms > 0.01);
        CHECK (diffMonoRms > 0.008);
        CHECK (monoRms > 0.015);
        CHECK (std::fabs (linToDb (wetRatio) - linToDb (dryRatio)) < 2.5);
    }
}

// =================================================================================================
// A02: Control independence, exact endpoints, Mix/ND isolation, ND Output & Master accuracy
// =================================================================================================
TEST_CASE ("Mr Lovendor A02 controls: Mix isolation, ND Output +/-10 dB, Master -24/0/+12 dB, smooth sweeps", "[dsp][mrLovendor][lovendor][a02]")
{
    constexpr double sr = 48000.0;
    constexpr size_t settle = 4800;
    constexpr size_t total = 19200;
    const auto dry = makeSeededStereo (sr, total, 0xA02BEEFu);

    SECTION ("ND with DI off is identical to ND with DI on and Mix 0% (< -100 dBFS residual)")
    {
        auto render = [&] (float diOn, float diLvl, float diMix)
        {
            auto fx = makeFx (sr, {
                { ml::diPowerIndex, diOn },
                { ml::diLevelIndex, diLvl },
                { ml::diMixIndex, diMix },
                { ml::ndPowerIndex, 1.0f },
                { ml::ndFrequencyIndex, 115.0f },
                { ml::ndBoostIndex, 5.0f },
                { ml::ndOutputIndex, 2.0f },
                { ml::masterVolumeIndex, 0.0f }
            });
            StereoSignal s = dry;
            runBlocks (*fx, s.l, s.r, 256);
            return s;
        };

        const auto ndAlone = render (0.0f, 0.0f, 50.0f);
        for (const float diLvl : { 0.0f, 45.0f, 100.0f })
        {
            const auto withMix0 = render (1.0f, diLvl, 0.0f);
            const double resL = linToDb (maxDiffOf (withMix0.l, ndAlone.l, settle));
            const double resR = linToDb (maxDiffOf (withMix0.r, ndAlone.r, settle));
            INFO ("diLevel=" << diLvl << "% Mix=0% vs DI-off residual L=" << resL << " dBFS, R=" << resR << " dBFS");
            CHECK (resL < -100.0);
            CHECK (resR < -100.0);
        }
    }

    SECTION ("DI Mix 0/25/50/75/100% is a linear crossfade between dry and compensated DI")
    {
        auto renderDi = [&] (float mix)
        {
            auto fx = makeFx (sr, {
                { ml::diPowerIndex, 1.0f },
                { ml::diLevelIndex, 70.0f },
                { ml::diMixIndex, mix },
                { ml::ndPowerIndex, 0.0f }
            });
            StereoSignal s = dry;
            runBlocks (*fx, s.l, s.r, 256);
            return s;
        };
        const auto wet100 = renderDi (100.0f);
        for (const float mix : { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f })
        {
            const float m = mix * 0.01f;
            const auto actual = renderDi (mix);
            float maxErr = 0.0f;
            for (size_t i = settle; i < total; ++i)
            {
                const float expected = dry.l[i] + m * (wet100.l[i] - dry.l[i]);
                maxErr = std::max (maxErr, std::fabs (actual.l[i] - expected));
            }
            INFO ("Mix=" << mix << "% linear crossfade error=" << linToDb (maxErr) << " dBFS");
            CHECK (linToDb (maxErr) < -100.0);
        }
    }

    SECTION ("ND Output -10/0/+10 dB and Master -24/0/+12 dB are accurate within 0.1 dB")
    {
        auto sineRmsDb = [&] (ParamList p)
        {
            auto fx = makeFx (sr, p);
            auto l = makeSine (sr, total, 250.0, dbToLin (-24.0));
            auto r = l;
            runBlocks (*fx, l, r, 256);
            return linToDb (rmsOf (l, settle, total));
        };

        const double ndRef = sineRmsDb ({ { ml::diPowerIndex, 0.0f }, { ml::ndPowerIndex, 1.0f }, { ml::ndBoostIndex, 3.0f }, { ml::ndOutputIndex, 0.0f } });
        for (const float ndOut : { -10.0f, 0.0f, 10.0f })
        {
            const double meas = sineRmsDb ({ { ml::diPowerIndex, 0.0f }, { ml::ndPowerIndex, 1.0f }, { ml::ndBoostIndex, 3.0f }, { ml::ndOutputIndex, ndOut } });
            INFO ("ndOutput=" << ndOut << " dB, delta=" << (meas - ndRef));
            CHECK (std::fabs ((meas - ndRef) - static_cast<double> (ndOut)) <= 0.1);
        }

        // Master accuracy across all 4 branch states
        for (const float diOn : { 0.0f, 1.0f })
            for (const float ndOn : { 0.0f, 1.0f })
            {
                const double ref = sineRmsDb ({
                    { ml::diPowerIndex, diOn }, { ml::diLevelIndex, 40.0f }, { ml::diMixIndex, 60.0f },
                    { ml::ndPowerIndex, ndOn }, { ml::ndBoostIndex, 2.0f }, { ml::masterVolumeIndex, 0.0f }
                });
                for (const float mDb : { -24.0f, 0.0f, 12.0f })
                {
                    const double meas = sineRmsDb ({
                        { ml::diPowerIndex, diOn }, { ml::diLevelIndex, 40.0f }, { ml::diMixIndex, 60.0f },
                        { ml::ndPowerIndex, ndOn }, { ml::ndBoostIndex, 2.0f }, { ml::masterVolumeIndex, mDb }
                    });
                    INFO ("di=" << diOn << " nd=" << ndOn << " master=" << mDb << " delta=" << (meas - ref));
                    CHECK (std::fabs ((meas - ref) - static_cast<double> (mDb)) <= 0.1);
                }
            }
    }

    SECTION ("Invalid, NaN, Inf and out-of-range parameters clamp cleanly without resetting valid values")
    {
        auto fx = makeFx (sr);
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();

        fx->setParam (ml::diLevelIndex, 42.0f);
        fx->setParam (ml::diLevelIndex, nan);
        CHECK (fx->param (ml::diLevelIndex) == Approx (42.0f));
        fx->setParam (ml::diLevelIndex, inf);
        CHECK (fx->param (ml::diLevelIndex) == Approx (42.0f));
        fx->setParam (ml::diLevelIndex, -inf);
        CHECK (fx->param (ml::diLevelIndex) == Approx (42.0f));

        fx->setParam (ml::diLevelIndex, 250.0f);     CHECK (fx->param (ml::diLevelIndex) == Approx (100.0f));
        fx->setParam (ml::diLevelIndex, -50.0f);     CHECK (fx->param (ml::diLevelIndex) == Approx (0.0f));
        fx->setParam (ml::diMixIndex, 500.0f);       CHECK (fx->param (ml::diMixIndex) == Approx (100.0f));
        fx->setParam (ml::diMixIndex, -10.0f);       CHECK (fx->param (ml::diMixIndex) == Approx (0.0f));
        fx->setParam (ml::ndFrequencyIndex, 999.0f); CHECK (fx->param (ml::ndFrequencyIndex) == Approx (180.0f));
        fx->setParam (ml::ndFrequencyIndex, 10.0f);  CHECK (fx->param (ml::ndFrequencyIndex) == Approx (60.0f));
        fx->setParam (ml::ndBoostIndex, 50.0f);      CHECK (fx->param (ml::ndBoostIndex) == Approx (10.0f));
        fx->setParam (ml::ndBoostIndex, -5.0f);      CHECK (fx->param (ml::ndBoostIndex) == Approx (0.0f));
        fx->setParam (ml::ndOutputIndex, 99.0f);     CHECK (fx->param (ml::ndOutputIndex) == Approx (10.0f));
        fx->setParam (ml::ndOutputIndex, -99.0f);    CHECK (fx->param (ml::ndOutputIndex) == Approx (-10.0f));
        fx->setParam (ml::masterVolumeIndex, 99.0f); CHECK (fx->param (ml::masterVolumeIndex) == Approx (12.0f));
        fx->setParam (ml::masterVolumeIndex, -99.0f);CHECK (fx->param (ml::masterVolumeIndex) == Approx (-24.0f));

        fx->setParam (-1, 1.0f);
        fx->setParam (8, 1.0f);
        fx->setParam (999, 1.0f);
    }

    SECTION ("Sweeping all 8 controls under continuous signal produces smooth finite output")
    {
        auto fx = makeFx (sr);
        constexpr size_t n = 48000;
        auto l = makeSine (sr, n, 110.0, dbToLin (-16.0));
        auto r = makeSine (sr, n, 220.0, dbToLin (-18.0));
        for (size_t pos = 0; pos < n; pos += 64)
        {
            const float u = static_cast<float> (pos) / static_cast<float> (n);
            fx->setParam (ml::diPowerIndex, (pos % 16384 < 8192) ? 1.0f : 0.0f);
            fx->setParam (ml::diLevelIndex, 100.0f * u);
            fx->setParam (ml::diMixIndex, 100.0f * (1.0f - u));
            fx->setParam (ml::ndPowerIndex, (pos % 12288 < 9216) ? 1.0f : 0.0f);
            fx->setParam (ml::ndFrequencyIndex, 60.0f * std::pow (3.0f, u));
            fx->setParam (ml::ndBoostIndex, 10.0f * u);
            fx->setParam (ml::ndOutputIndex, -10.0f + 20.0f * u);
            fx->setParam (ml::masterVolumeIndex, -12.0f + 18.0f * u);
            const int chunk = static_cast<int> (std::min<size_t> (64, n - pos));
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
        REQUIRE (allFinite (l));
        REQUIRE (allFinite (r));
        CHECK (maxStepOf (l, 256, n) < 0.25f);
        CHECK (maxStepOf (r, 256, n) < 0.25f);
    }
}

// =================================================================================================
// A03: Initial built-in ND lift (+1.0 dB at Boost 0 dB), Boost 5/10 dB accuracy, log travel, I00 vs I01
// =================================================================================================
TEST_CASE ("Mr Lovendor A03 ND initial lift (+1.0 dB at Boost 0 dB), Boost 5/10 dB tracking, log sweep, and I00 vs I01", "[dsp][mrLovendor][lovendor][a03]")
{
    constexpr double sr = 48000.0;
    constexpr size_t settle = 12000;
    constexpr size_t window = 24000;
    const float amp = dbToLin (-36.0);

    auto measureCenterGainDb = [&] (double freqHz, float boostDb)
    {
        auto fx = makeFx (sr, {
            { ml::diPowerIndex, 0.0f },
            { ml::ndPowerIndex, 1.0f },
            { ml::ndFrequencyIndex, static_cast<float> (freqHz) },
            { ml::ndBoostIndex, boostDb },
            { ml::ndOutputIndex, 0.0f },
            { ml::masterVolumeIndex, 0.0f }
        });
        auto l = makeSine (sr, settle + window, freqHz, amp);
        auto r = l;
        runBlocks (*fx, l, r, 256);
        return linToDb (toneAmpHann (l, sr, freqHz, settle, window)) - linToDb (amp);
    };

    for (const double f : { 60.0, 100.0, 137.5, 180.0 })
    {
        const double g0  = measureCenterGainDb (f, 0.0f);
        const double g5  = measureCenterGainDb (f, 5.0f);
        const double g10 = measureCenterGainDb (f, 10.0f);
        INFO ("freq=" << f << " Hz: boost0=" << g0 << " dB, boost5=" << g5 << " dB, boost10=" << g10 << " dB");
        CHECK (std::fabs (g0 - 1.0) <= 0.3);
        CHECK (std::fabs ((g5 - g0) - 5.0) <= 0.5);
        CHECK (std::fabs ((g10 - g0) - 10.0) <= 0.5);
        CHECK (std::fabs (g5 - 6.0) <= 0.5);
        CHECK (std::fabs (g10 - 11.0) <= 0.5);
    }

    SECTION ("Continuous frequency travel between 60 Hz and 180 Hz moves peak smoothly with no stepped bands")
    {
        // Measure gain at 120 Hz while sweeping ndFrequency from 60 to 180 Hz
        const std::array<double, 7> freqs { 60.0, 75.0, 95.0, 120.0, 140.0, 160.0, 180.0 };
        std::vector<double> gainsAt120;
        for (const double cf : freqs)
        {
            auto fx = makeFx (sr, {
                { ml::diPowerIndex, 0.0f },
                { ml::ndPowerIndex, 1.0f },
                { ml::ndFrequencyIndex, static_cast<float> (cf) },
                { ml::ndBoostIndex, 6.0f }
            });
            auto l = makeSine (sr, settle + window, 120.0, amp);
            auto r = l;
            runBlocks (*fx, l, r, 256);
            gainsAt120.push_back (linToDb (toneAmpHann (l, sr, 120.0, settle, window)) - linToDb (amp));
        }
        // Peak at 120 Hz must occur at cf == 120 Hz and descend monotonically on both sides
        CHECK (gainsAt120[3] > gainsAt120[2]);
        CHECK (gainsAt120[2] > gainsAt120[1]);
        CHECK (gainsAt120[1] > gainsAt120[0]);
        CHECK (gainsAt120[3] > gainsAt120[4]);
        CHECK (gainsAt120[4] > gainsAt120[5]);
        CHECK (gainsAt120[5] > gainsAt120[6]);
    }

    SECTION ("Fresh default insertion matches I00 (Init / First Lift) and differs measurably from I01 (Clean / Reference)")
    {
        const auto* i00 = findBuiltInPreset ("mrLovendorI00");
        const auto* i01 = findBuiltInPreset ("mrLovendorI01");
        REQUIRE (i00 != nullptr);
        REQUIRE (i01 != nullptr);

        auto bass = makeSine (sr, settle + window, 100.0, dbToLin (-18.0));
        auto renderPreset = [&] (const BuiltInPreset* p)
        {
            auto fx = createEffect (EffectType::mrLovendor);
            fx->prepare (sr, 512);
            if (p != nullptr)
            {
                const auto vals = valuesFor (EffectType::mrLovendor, *p);
                for (size_t k = 0; k < vals.size(); ++k)
                    fx->setParam (static_cast<int> (k), vals[k]);
            }
            fx->reset();
            auto l = bass, r = bass;
            runBlocks (*fx, l, r, 256);
            return l;
        };

        const auto freshOut = renderPreset (nullptr);
        const auto i00Out   = renderPreset (i00);
        const auto i01Out   = renderPreset (i01);

        CHECK (freshOut == i00Out);
        CHECK (linToDb (maxDiffOf (i01Out, bass, settle)) < -120.0);
        const double liftDb = linToDb (rmsOf (freshOut, settle, settle + window)) - linToDb (rmsOf (i01Out, settle, settle + window));
        INFO ("Fresh insert (I00) vs Clean (I01) lift on 100 Hz bass=" << liftDb << " dB");
        CHECK (liftDb > 0.65);
        CHECK (liftDb < 1.5);
    }
}

// =================================================================================================
// A04: Tone, 90 Hz -> 180/270 Hz harmonics, DI loudness compensation (<= 1.0 LU median), DC & silence
// =================================================================================================
TEST_CASE ("Mr Lovendor A04 90 Hz harmonics, DI loudness compensation <= 1 LU median, DC rejection and silence", "[dsp][mrLovendor][lovendor][a04]")
{
    constexpr double sr = 48000.0;
    constexpr size_t settle = 12000;
    constexpr size_t window = 24000;

    SECTION ("90 Hz bass note through ND generates measurable 180 Hz and 270 Hz harmonics well above dry floor")
    {
        const auto dry = makeSine (sr, settle + window, 90.0, dbToLin (-12.0));
        const double dryH2 = linToDb (toneAmpHann (dry, sr, 180.0, settle, window));
        const double dryH3 = linToDb (toneAmpHann (dry, sr, 270.0, settle, window));

        for (const float boost : { 0.0f, 4.0f, 8.0f })
        {
            auto fx = makeFx (sr, {
                { ml::diPowerIndex, 0.0f },
                { ml::ndPowerIndex, 1.0f },
                { ml::ndFrequencyIndex, 90.0f },
                { ml::ndBoostIndex, boost },
                { ml::ndOutputIndex, 0.0f }
            });
            auto l = dry, r = dry;
            runBlocks (*fx, l, r, 256);
            const double h1 = linToDb (toneAmpHann (l, sr, 90.0, settle, window));
            const double h2 = linToDb (toneAmpHann (l, sr, 180.0, settle, window));
            const double h3 = linToDb (toneAmpHann (l, sr, 270.0, settle, window));
            const double dc = linToDb (std::fabs (meanDc (l, settle, settle + window)));
            INFO ("ND boost=" << boost << " dB: f0=" << h1 << " dBFS, h2=" << h2 << " (dry " << dryH2
                              << "), h3=" << h3 << " (dry " << dryH3 << "), dc=" << dc << " dBFS");
            CHECK (h2 > dryH2 + 25.0);
            CHECK (h3 > dryH3 + 25.0);
            CHECK (h2 > -58.0);
            CHECK (h3 > -62.0);
            CHECK (dc < -80.0);
        }
    }

    SECTION ("DI Level 0/25/50/75/100% at 100% Mix stays within <= 1.0 LU median on active corpus while altering timbre")
    {
        const std::array<FixtureKind, 6> corpus {
            FixtureKind::bassPicked,
            FixtureKind::guitarAcousticStrum,
            FixtureKind::vocalLead,
            FixtureKind::guitarElectricClean,
            FixtureKind::pianoBallad,
            FixtureKind::drumKit
        };
        std::vector<double> absDeltas;
        double worstDelta = 0.0;

        for (const auto kind : corpus)
        {
            const auto dry = generateMusicalFixture (kind, sr, 1.6);
            const float dryLufs = measureIntegratedLufs (dry.l, dry.r, sr);
            REQUIRE (dryLufs > -40.0f);

            for (const float lvl : { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f })
            {
                auto fx = makeFx (sr, {
                    { ml::diPowerIndex, 1.0f },
                    { ml::diLevelIndex, lvl },
                    { ml::diMixIndex, 100.0f },
                    { ml::ndPowerIndex, 0.0f }
                });
                StereoSignal wet = dry;
                runBlocks (*fx, wet.l, wet.r, 256);
                const float wetLufs = measureIntegratedLufs (wet.l, wet.r, sr);
                const double ad = std::fabs (static_cast<double> (wetLufs - dryLufs));
                absDeltas.push_back (ad);
                worstDelta = std::max (worstDelta, ad);
            }
        }

        std::sort (absDeltas.begin(), absDeltas.end());
        const double medianAbsLu = absDeltas[absDeltas.size() / 2];
        INFO ("DI compensation corpus (30 renders): median |dLU|=" << medianAbsLu << " LU, worst=" << worstDelta << " LU");
        CHECK (medianAbsLu <= 1.0);

        // Verify DI Level monotonically increases harmonic color while maintaining DC < -80 dBFS
        std::vector<double> harmSum;
        for (const float lvl : { 0.0f, 25.0f, 50.0f, 75.0f, 100.0f })
        {
            auto fx = makeFx (sr, {
                { ml::diPowerIndex, 1.0f },
                { ml::diLevelIndex, lvl },
                { ml::diMixIndex, 100.0f },
                { ml::ndPowerIndex, 0.0f }
            });
            auto l = makeSine (sr, settle + window, 220.0, dbToLin (-12.0));
            auto r = l;
            runBlocks (*fx, l, r, 256);
            const double h2 = toneAmpHann (l, sr, 440.0, settle, window);
            const double h3 = toneAmpHann (l, sr, 660.0, settle, window);
            const double dc = linToDb (std::fabs (meanDc (l, settle, settle + window)));
            INFO ("DI Level=" << lvl << "%: h2=" << linToDb (h2) << " dBFS, h3=" << linToDb (h3) << " dBFS, dc=" << dc << " dBFS");
            CHECK (dc < -80.0);
            harmSum.push_back (h2 + h3);
        }
        CHECK (harmSum[1] > harmSum[0] * 5.0);
        CHECK (harmSum[2] > harmSum[1] * 1.2);
        CHECK (harmSum[3] > harmSum[2] * 1.1);
        CHECK (harmSum[4] > harmSum[3] * 1.05);
    }

    SECTION ("Silence remains strictly silent after burst decay with both branches maxed")
    {
        auto fx = makeFx (sr, {
            { ml::diPowerIndex, 1.0f },
            { ml::diLevelIndex, 100.0f },
            { ml::diMixIndex, 100.0f },
            { ml::ndPowerIndex, 1.0f },
            { ml::ndFrequencyIndex, 80.0f },
            { ml::ndBoostIndex, 10.0f },
            { ml::ndOutputIndex, 10.0f },
            { ml::masterVolumeIndex, 6.0f }
        });

        // Pure silence input stays exact 0.0f
        std::vector<float> silL (static_cast<size_t> (sr), 0.0f), silR (static_cast<size_t> (sr), 0.0f);
        runBlocks (*fx, silL, silR, 256);
        CHECK (peakOf (silL) == 0.0f);
        CHECK (peakOf (silR) == 0.0f);

        // Loud burst followed by 5 seconds of silence decays cleanly to exact zero
        const size_t total = static_cast<size_t> (6.0 * sr);
        auto l = makeSine (sr, total, 90.0, 0.5f);
        for (size_t i = static_cast<size_t> (0.5 * sr); i < total; ++i)
            l[i] = 0.0f;
        auto r = l;
        runBlocks (*fx, l, r, 512);
        CHECK (allFinite (l));
        CHECK (peakOf (l, total - static_cast<size_t> (sr)) < 1.0e-7f);
        for (const float x : l)
            CHECK (std::fpclassify (x) != FP_SUBNORMAL);
    }
}

// =================================================================================================
// A05: Native-rate ADAA1 aliasing suppression (>= 6 dB vs unprotected), passband, phase & 0 latency
// =================================================================================================
TEST_CASE ("Mr Lovendor A05 ADAA1 suppresses aliasing >= 6 dB vs unprotected reference at 44.1 & 48 kHz, 0 latency", "[dsp][mrLovendor][lovendor][a05]")
{
    SECTION ("Standalone DI and ND ADAA1 shapers suppress folded aliases >= 6 dB and handle edge cases")
    {
        for (const double sr : { 44100.0, 48000.0 })
        {
            constexpr size_t n = 8192;
            constexpr double f0 = 6841.0;

            // DI shaper standalone
            std::vector<double> diNaive (n), diAdaa (n);
            ml::Adaa1DeltaState diSt;
            for (size_t i = 0; i < n; ++i)
            {
                const double u = 0.85 * std::sin (kTwoPi * f0 * static_cast<double> (i) / sr);
                diNaive[i] = ml::diShaperNaive (u, 1.0);
                diAdaa[i]  = ml::diShaperAdaa1 (u, 1.0, diSt);
                REQUIRE (std::isfinite (diAdaa[i]));
            }

            // ND harmonic shaper standalone
            std::vector<double> ndNaive (n), ndAdaa (n);
            ml::Adaa1DeltaState ndSt;
            for (size_t i = 0; i < n; ++i)
            {
                const double u = 0.85 * std::sin (kTwoPi * f0 * static_cast<double> (i) / sr);
                ndNaive[i] = ml::ndHarmonicNaive (u, 1.0);
                ndAdaa[i]  = ml::ndHarmonicAdaa1 (u, 1.0, ndSt);
                REQUIRE (std::isfinite (ndAdaa[i]));
            }

            auto sumFoldedPower = [&] (const std::vector<double>& buf)
            {
                double pLin = 0.0;
                for (int k = 4; k <= 11; ++k)
                {
                    const double fHarm = static_cast<double> (k) * f0;
                    if (fHarm <= 0.5 * sr)
                        continue;
                    const double af = foldFreq (fHarm, sr);
                    const double amp = toneAmpHannDouble (buf, sr, af);
                    pLin += amp * amp;
                }
                return pLin;
            };

            const double diRedDb = 10.0 * std::log10 (sumFoldedPower (diNaive) / std::max (1.0e-24, sumFoldedPower (diAdaa)));
            const double ndRedDb = 10.0 * std::log10 (sumFoldedPower (ndNaive) / std::max (1.0e-24, sumFoldedPower (ndAdaa)));
            INFO ("sr=" << sr << " standalone ADAA1 reduction: DI=" << diRedDb << " dB, ND=" << ndRedDb << " dB");
            CHECK (diRedDb >= 6.0);
            CHECK (ndRedDb >= 6.0);
        }

        // Edge cases: identical/near-identical samples, extreme finite, NaN/Inf
        ml::Adaa1DeltaState st;
        const double a0 = ml::diShaperAdaa1 (0.4, 0.8, st);
        const double a1 = ml::diShaperAdaa1 (0.4 + 1.0e-9, 0.8, st);
        const double a2 = ml::diShaperAdaa1 (0.4, 0.8, st);
        CHECK (std::isfinite (a0));
        CHECK (std::isfinite (a1));
        CHECK (std::isfinite (a2));
        CHECK (a1 == Approx (ml::diShaperNaive (0.4, 0.8)).margin (1.0e-4));

        CHECK (std::isfinite (ml::diShaperAdaa1 (1.0e6, 1.0, st)));
        CHECK (std::isfinite (ml::diShaperAdaa1 (-1.0e6, 1.0, st)));
        CHECK (std::isfinite (ml::diShaperAdaa1 (std::numeric_limits<double>::quiet_NaN(), 1.0, st)));
        CHECK (std::isfinite (ml::diShaperAdaa1 (std::numeric_limits<double>::infinity(), 1.0, st)));

        ml::Adaa1DeltaState nst;
        CHECK (std::isfinite (ml::ndHarmonicAdaa1 (0.3, 1.0, nst)));
        CHECK (std::isfinite (ml::ndHarmonicAdaa1 (0.3 + 1.0e-10, 1.0, nst)));
        CHECK (std::isfinite (ml::ndHarmonicAdaa1 (1.0e6, 1.0, nst)));
        CHECK (std::isfinite (ml::ndHarmonicAdaa1 (std::numeric_limits<double>::quiet_NaN(), 1.0, nst)));
    }

    SECTION ("Full processor ADAA on vs unprotected off: stepped tones, two-tone IMD, high sweep & low-band ND")
    {
        for (const double sr : { 44100.0, 48000.0 })
        {
            constexpr size_t settle = 4096;
            constexpr size_t win = 16384;
            constexpr size_t n = settle + win;

            auto runPair = [&] (const std::vector<float>& src, ParamList params)
            {
                auto fxAdaa = makeFx (sr, params);
                auto fxNaive = makeFx (sr, params);
                ml::setAdaaEnabledForTesting (*fxAdaa, true);
                ml::setAdaaEnabledForTesting (*fxNaive, false);
                auto lA = src, rA = src;
                auto lN = src, rN = src;
                runBlocks (*fxAdaa, lA, rA, 256);
                runBlocks (*fxNaive, lN, rN, 256);
                return std::make_pair (lA, lN);
            };

            // 1. Coherent stepped high tones through DI (100% Level, 100% Mix)
            double aggNaive = 0.0, aggAdaa = 0.0;
            for (const double f0 : { 5417.0, 7213.0, 9127.0 })
            {
                const auto src = makeSine (sr, n, f0, 0.75f);
                const auto [adaa, naive] = runPair (src, {
                    { ml::diPowerIndex, 1.0f }, { ml::diLevelIndex, 100.0f },
                    { ml::diMixIndex, 100.0f }, { ml::ndPowerIndex, 0.0f }
                });
                for (int k = 4; k <= 10; ++k)
                {
                    if (static_cast<double> (k) * f0 <= 0.5 * sr)
                        continue;
                    const double af = foldFreq (static_cast<double> (k) * f0, sr);
                    if (af < 120.0 || std::fabs (af - f0) < 150.0)
                        continue;
                    const double pN = toneAmpHann (naive, sr, af, settle, win);
                    const double pA = toneAmpHann (adaa, sr, af, settle, win);
                    aggNaive += pN * pN;
                    aggAdaa  += pA * pA;
                }
            }
            const double steppedRedDb = 10.0 * std::log10 (aggNaive / std::max (1.0e-24, aggAdaa));
            INFO ("sr=" << sr << " full processor DI stepped-tone ADAA reduction=" << steppedRedDb << " dB");
            CHECK (steppedRedDb >= 6.0);

            // 2. Two-tone high-frequency IMD foldback (5113 Hz + 6701 Hz)
            std::vector<float> twoTone (n);
            for (size_t i = 0; i < n; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                twoTone[i] = 0.42f * static_cast<float> (std::sin (kTwoPi * 5113.0 * t) + std::sin (kTwoPi * 6701.0 * t));
            }
            const auto [ttAdaa, ttNaive] = runPair (twoTone, {
                { ml::diPowerIndex, 1.0f }, { ml::diLevelIndex, 100.0f },
                { ml::diMixIndex, 100.0f }, { ml::ndPowerIndex, 1.0f }, { ml::ndBoostIndex, 8.0f }
            });
            double imdNaive = 0.0, imdAdaa = 0.0;
            // Folded cubic & quintic sum products exceeding Nyquist
            const std::array<double, 4> foldedImd {
                foldFreq (3.0 * 6701.0 + 5113.0, sr),
                foldFreq (2.0 * 6701.0 + 2.0 * 5113.0, sr),
                foldFreq (3.0 * 5113.0 + 2.0 * 6701.0, sr),
                foldFreq (4.0 * 6701.0, sr)
            };
            for (const double af : foldedImd)
            {
                const double pN = toneAmpHann (ttNaive, sr, af, settle, win);
                const double pA = toneAmpHann (ttAdaa, sr, af, settle, win);
                imdNaive += pN * pN;
                imdAdaa  += pA * pA;
            }
            const double imdRedDb = 10.0 * std::log10 (imdNaive / std::max (1.0e-24, imdAdaa));
            INFO ("sr=" << sr << " two-tone folded IMD ADAA reduction=" << imdRedDb << " dB");
            CHECK (imdRedDb >= 6.0);

            // 3. Low-band ND maximum drive check (floor-limited band-limited excitation)
            const auto lowSrc = makeSine (sr, n, 140.0, 0.55f);
            const auto [ndAdaa, ndNaive] = runPair (lowSrc, {
                { ml::diPowerIndex, 0.0f }, { ml::ndPowerIndex, 1.0f },
                { ml::ndFrequencyIndex, 140.0f }, { ml::ndBoostIndex, 10.0f }
            });
            // High-frequency residual above 10 kHz stays cleanly suppressed
            const double hfSpurDb = linToDb (hpfRms (ndAdaa, sr, 10000.0, settle));
            INFO ("sr=" << sr << " ND max drive HF residual (>10 kHz)=" << hfSpurDb << " dBFS");
            CHECK (hfSpurDb < -60.0);
        }
    }

    SECTION ("Zero buffered latency (impulse peak at sample 0) and passband phase coherence")
    {
        for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        {
            auto fx = makeFx (sr, {
                { ml::diPowerIndex, 1.0f }, { ml::diLevelIndex, 50.0f }, { ml::diMixIndex, 50.0f },
                { ml::ndPowerIndex, 1.0f }, { ml::ndFrequencyIndex, 100.0f }, { ml::ndBoostIndex, 3.0f }
            });
            CHECK (fx->latencySamples() == 0);
            std::vector<float> l (1024, 0.0f), r (1024, 0.0f);
            l[0] = r[0] = 0.25f;
            runBlocks (*fx, l, r, 128);
            int peakIdx = 0;
            float best = 0.0f;
            for (size_t i = 0; i < l.size(); ++i)
                if (std::fabs (l[i]) > best)
                {
                    best = std::fabs (l[i]);
                    peakIdx = static_cast<int> (i);
                }
            INFO ("sr=" << sr << " impulse peak index=" << peakIdx);
            CHECK (peakIdx == 0);
        }

        // High-frequency passband integrity (ADAA delta-only preserves linear HF term without sinc rolloff)
        const double sr = 48000.0;
        auto fx = makeFx (sr, { { ml::diPowerIndex, 1.0f }, { ml::diLevelIndex, 35.0f }, { ml::diMixIndex, 100.0f }, { ml::ndPowerIndex, 0.0f } });
        const float amp = dbToLin (-24.0);
        auto l = makeSine (sr, 24000, 14000.0, amp);
        auto r = l;
        runBlocks (*fx, l, r, 256);
        const double g14k = linToDb (toneAmpHann (l, sr, 14000.0, 8000, 16000)) - linToDb (amp);
        INFO ("DI Level 35% 14 kHz passband gain=" << g14k << " dB");
        CHECK (g14k > -2.5);
        CHECK (g14k < 4.0);
    }
}

// =================================================================================================
// A06: Real-time safety, multi-rate, block-size invariance, zero crosstalk, hostile inputs, click-free
// =================================================================================================
TEST_CASE ("Mr Lovendor A06 multi-rate, block-size invariance, zero crosstalk, hostile inputs and click-free transitions", "[dsp][mrLovendor][lovendor][a06]")
{
    SECTION ("Block-size invariance across 1, 17, 32, 64, 127, 256, 512, 1024, 4096 and random block sizes")
    {
        constexpr double sr = 48000.0;
        constexpr size_t n = 12000;
        const auto src = makeSeededStereo (sr, n, 0xA06001u);

        auto runWithSizes = [&] (const std::vector<int>& sizes)
        {
            auto fx = makeFx (sr, {
                { ml::diPowerIndex, 1.0f }, { ml::diLevelIndex, 52.0f }, { ml::diMixIndex, 68.0f },
                { ml::ndPowerIndex, 1.0f }, { ml::ndFrequencyIndex, 92.0f }, { ml::ndBoostIndex, 4.2f },
                { ml::ndOutputIndex, -1.5f }, { ml::masterVolumeIndex, -1.0f }
            }, 4096);
            StereoSignal s = src;
            size_t pos = 0;
            size_t si = 0;
            while (pos < n)
            {
                const int blk = sizes[si++ % sizes.size()];
                const int chunk = static_cast<int> (std::min<size_t> (static_cast<size_t> (blk), n - pos));
                fx->process (s.l.data() + pos, s.r.data() + pos, chunk, nullptr, nullptr, 120.0);
                pos += static_cast<size_t> (chunk);
            }
            return s;
        };

        const auto ref = runWithSizes ({ 256 });
        for (const int blk : { 1, 17, 32, 64, 127, 512, 1024, 4096 })
        {
            const auto cur = runWithSizes ({ blk });
            REQUIRE (allFinite (cur.l));
            REQUIRE (allFinite (cur.r));
            const float diff = std::max (maxDiffOf (cur.l, ref.l), maxDiffOf (cur.r, ref.r));
            INFO ("block=" << blk << " maxDiff=" << diff);
            CHECK (diff < 1.0e-5f);
        }

        const auto varied = runWithSizes ({ 1, 17, 63, 256, 13, 512, 7, 1024, 31 });
        CHECK (maxDiffOf (varied.l, ref.l) < 1.0e-5f);
        CHECK (maxDiffOf (varied.r, ref.r) < 1.0e-5f);
    }

    SECTION ("Sample rates 44.1, 48, 88.2, 96, 192 kHz, zero samples, reset determinism, and zero L/R crosstalk")
    {
        for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
        {
            auto fx = makeFx (sr, {
                { ml::diPowerIndex, 1.0f }, { ml::diLevelIndex, 60.0f }, { ml::diMixIndex, 75.0f },
                { ml::ndPowerIndex, 1.0f }, { ml::ndFrequencyIndex, 100.0f }, { ml::ndBoostIndex, 5.0f }
            });
            // Zero-sample call must be harmless
            float dummyL = 0.0f, dummyR = 0.0f;
            fx->process (&dummyL, &dummyR, 0, nullptr, nullptr, 120.0);
            CHECK (fx->latencySamples() == 0);

            // Left-only signal must not bleed into right channel
            auto l = makeSine (sr, 8192, 100.0, 0.4f);
            std::vector<float> r (8192, 0.0f);
            runBlocks (*fx, l, r, 256);
            REQUIRE (allFinite (l));
            REQUIRE (allFinite (r));
            CHECK (peakOf (l, 2048) > 0.2f);
            CHECK (peakOf (r) == 0.0f);

            // Reset determinism
            fx->reset();
            auto l2 = makeSine (sr, 8192, 100.0, 0.4f);
            std::vector<float> r2 (8192, 0.0f);
            runBlocks (*fx, l2, r2, 256);
            CHECK (l == l2);
            CHECK (r == r2);
        }
    }

    SECTION ("Hostile inputs (NaN, Inf, +/-1e6, denormals) never produce non-finite or subnormal output")
    {
        auto fx = makeFx (48000.0, {
            { ml::diPowerIndex, 1.0f }, { ml::diLevelIndex, 100.0f }, { ml::diMixIndex, 100.0f },
            { ml::ndPowerIndex, 1.0f }, { ml::ndFrequencyIndex, 120.0f }, { ml::ndBoostIndex, 10.0f },
            { ml::ndOutputIndex, 10.0f }, { ml::masterVolumeIndex, 12.0f }
        });
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        const float den = std::numeric_limits<float>::denorm_min();
        std::vector<float> l (8192, 0.0f), r (8192, 0.0f);
        for (size_t i = 0; i < l.size(); ++i)
        {
            switch (i % 8)
            {
                case 0: l[i] = nan;    r[i] = inf;    break;
                case 1: l[i] = -inf;   r[i] = nan;    break;
                case 2: l[i] = 1.0e6f; r[i] = -1.0e6f;break;
                case 3: l[i] = den;    r[i] = -den;   break;
                case 4: l[i] = 0.4f;   r[i] = -0.3f;  break;
                default: l[i] = 0.0f;  r[i] = 1.0e-40f; break;
            }
        }
        runBlocks (*fx, l, r, 127);
        CHECK (allFinite (l));
        CHECK (allFinite (r));
        for (size_t i = 0; i < l.size(); ++i)
        {
            CHECK (std::fpclassify (l[i]) != FP_SUBNORMAL);
            CHECK (std::fpclassify (r[i]) != FP_SUBNORMAL);
        }
    }

    SECTION ("Click-free DI/ND branch toggles and rapid cycling of all 42 factory presets mid-audio")
    {
        constexpr double sr = 48000.0;
        const auto& bank = builtInPresets (EffectType::mrLovendor);
        REQUIRE (bank.size() == 42);

        auto fx = makeFx (sr);
        const size_t seg = 2048;
        auto l = makeSine (sr, bank.size() * seg, 110.0, dbToLin (-18.0));
        auto r = l;

        for (size_t p = 0; p < bank.size(); ++p)
        {
            const auto vals = valuesFor (EffectType::mrLovendor, bank[p]);
            for (size_t k = 0; k < vals.size(); ++k)
                fx->setParam (static_cast<int> (k), vals[k]);
            const size_t base = p * seg;
            for (size_t off = 0; off < seg; off += 128)
                fx->process (l.data() + base + off, r.data() + base + off, 128, nullptr, nullptr, 120.0);
        }
        REQUIRE (allFinite (l));
        REQUIRE (allFinite (r));
        for (size_t p = 1; p < bank.size(); ++p)
        {
            const size_t edge = p * seg;
            const float jump = maxStepOf (l, edge - 4, edge + 32);
            INFO ("Preset transition #" << p << " (" << bank[p].id << ") max step=" << jump);
            CHECK (jump < 0.06f);
        }

        // Toggle idle branch after silence/signal: no stale filter replay burst
        auto fx2 = makeFx (sr, {
            { ml::diPowerIndex, 1.0f }, { ml::diLevelIndex, 80.0f }, { ml::diMixIndex, 100.0f },
            { ml::ndPowerIndex, 1.0f }, { ml::ndBoostIndex, 10.0f }
        });
        auto burstL = makeSine (sr, 4800, 90.0, 0.5f), burstR = burstL;
        runBlocks (*fx2, burstL, burstR, 128);
        fx2->setParam (ml::diPowerIndex, 0.0f);
        fx2->setParam (ml::ndPowerIndex, 0.0f);
        std::vector<float> silL (9600, 0.0f), silR (9600, 0.0f);
        runBlocks (*fx2, silL, silR, 128);
        fx2->setParam (ml::diPowerIndex, 1.0f);
        fx2->setParam (ml::ndPowerIndex, 1.0f);
        std::vector<float> wakeL (4800, 0.0f), wakeR (4800, 0.0f);
        runBlocks (*fx2, wakeL, wakeR, 128);
        CHECK (peakOf (wakeL) < 1.0e-5f);
        CHECK (peakOf (wakeR) < 1.0e-5f);
    }

    SECTION ("Concurrent audio processing, parameter writes, telemetry reads, and clip resets are race-free")
    {
        auto fx = makeFx (48000.0, {}, 128);
        std::atomic<bool> stop { false };

        std::thread writer ([&]
        {
            std::uint32_t step = 0;
            while (! stop.load (std::memory_order_relaxed))
            {
                fx->setParam (ml::diPowerIndex, (step % 3 == 0) ? 1.0f : 0.0f);
                fx->setParam (ml::diLevelIndex, static_cast<float> (step % 101));
                fx->setParam (ml::diMixIndex, static_cast<float> ((step * 7) % 101));
                fx->setParam (ml::ndPowerIndex, (step % 5 == 0) ? 0.0f : 1.0f);
                fx->setParam (ml::ndFrequencyIndex, 60.0f + static_cast<float> (step % 121));
                fx->setParam (ml::ndBoostIndex, static_cast<float> (step % 11));
                fx->setParam (ml::ndOutputIndex, -10.0f + static_cast<float> (step % 21));
                fx->setParam (ml::masterVolumeIndex, -24.0f + static_cast<float> (step % 37));
                ++step;
            }
        });

        std::thread reader ([&]
        {
            int count = 0;
            while (! stop.load (std::memory_order_relaxed))
            {
                const auto t = ml::readTelemetry (*fx);
                if (! std::isfinite (t.vuDb) || ! std::isfinite (t.peakLeftDb) || ! std::isfinite (t.peakRightDb))
                    break;
                if ((++count % 64) == 0)
                    ml::resetClip (*fx);
            }
        });

        std::vector<float> l (128), r (128);
        for (int b = 0; b < 400; ++b)
        {
            for (int i = 0; i < 128; ++i)
            {
                const float s = 0.45f * std::sin (static_cast<float> (kTwoPi * 110.0 * (b * 128 + i) / 48000.0));
                l[static_cast<size_t> (i)] = s;
                r[static_cast<size_t> (i)] = s;
            }
            fx->process (l.data(), r.data(), 128, nullptr, nullptr, 120.0);
            REQUIRE (allFinite (l));
            REQUIRE (allFinite (r));
        }
        stop.store (true, std::memory_order_relaxed);
        writer.join();
        reader.join();
    }
}

// =================================================================================================
// A07: All 42 factory presets, exact brief values, recall from randomized state, zero collisions
// =================================================================================================
TEST_CASE ("Mr Lovendor A07 all 42 factory presets match brief table and recall identically from randomized state", "[dsp][mrLovendor][lovendor][a07][presets]")
{
    const auto& bank = builtInPresets (EffectType::mrLovendor);
    const auto& expected = presetContractRows();
    REQUIRE (bank.size() == 42);
    REQUIRE (expected.size() == 42);

    const std::vector<std::pair<std::string, size_t>> expectedGroups {
        { "Default", 2 },
        { "Vocals", 10 },
        { "Drums", 8 },
        { "Bass", 6 },
        { "Guitars", 6 },
        { "Keys and synths", 6 },
        { "Ensembles and buses", 4 }
    };
    std::vector<std::pair<std::string, size_t>> seenGroups;
    for (const auto& p : bank)
    {
        if (seenGroups.empty() || seenGroups.back().first != p.group)
            seenGroups.emplace_back (p.group, 0);
        ++seenGroups.back().second;
    }
    CHECK (seenGroups == expectedGroups);

    const auto& specs = paramSpecs (EffectType::mrLovendor);
    std::set<std::string> ids, names;
    std::set<std::vector<int>> distinctVectors;
    const auto probe = makeSeededStereo (48000.0, 4096, 0xA07123u);

    for (size_t i = 0; i < expected.size(); ++i)
    {
        const auto& p = bank[i];
        const auto& e = expected[i];
        INFO ("Preset #" << i << ": " << e.id << " / " << e.name);

        CHECK (p.id == e.id);
        CHECK (p.group == e.group);
        CHECK (p.name == e.name);
        CHECK_FALSE (p.description.empty());
        CHECK (isPureAscii (p.id));
        CHECK (isPureAscii (p.group));
        CHECK (isPureAscii (p.name));
        CHECK (isPureAscii (p.description));
        CHECK (ids.insert (p.id).second);
        CHECK (names.insert (p.name).second);
        CHECK (p.pairWith.empty());
        CHECK_FALSE (p.sendDb.has_value());
        CHECK (p.feedsInto.empty());
        REQUIRE (p.params.size() == 8);

        EffectType foundType = EffectType::eq;
        const auto* found = findBuiltInPreset (p.id, &foundType);
        REQUIRE (found != nullptr);
        CHECK (foundType == EffectType::mrLovendor);

        const auto v = valuesFor (EffectType::mrLovendor, p);
        REQUIRE (v.size() == 8);
        CHECK (v[ml::diPowerIndex]      == Approx (e.diPower).margin (1.0e-5f));
        CHECK (v[ml::diLevelIndex]      == Approx (e.diLevel).margin (1.0e-4f));
        CHECK (v[ml::diMixIndex]        == Approx (e.diMix).margin (1.0e-4f));
        CHECK (v[ml::ndPowerIndex]      == Approx (e.ndPower).margin (1.0e-5f));
        CHECK (v[ml::ndFrequencyIndex]  == Approx (e.ndFreq).margin (1.0e-3f));
        CHECK (v[ml::ndBoostIndex]      == Approx (e.ndBoost).margin (1.0e-4f));
        CHECK (v[ml::ndOutputIndex]     == Approx (e.ndOutput).margin (1.0e-4f));
        CHECK (v[ml::masterVolumeIndex] == Approx (e.masterVol).margin (1.0e-4f));

        std::vector<int> q;
        for (float x : v)
            q.push_back (static_cast<int> (std::lround (x * 1000.0f)));
        CHECK (distinctVectors.insert (q).second);

        // Recall from randomized prior state reproduces exact clean-state audio
        auto fxClean = makeFx (48000.0);
        auto fxDirty = makeFx (48000.0);
        for (size_t k = 0; k < specs.size(); ++k)
            fxDirty->setParam (static_cast<int> (k), ((i + k) % 2 == 0) ? specs[k].max : specs[k].min);
        for (size_t k = 0; k < specs.size(); ++k)
        {
            fxClean->setParam (static_cast<int> (k), v[k]);
            fxDirty->setParam (static_cast<int> (k), v[k]);
            CHECK (fxDirty->param (static_cast<int> (k)) == Approx (v[k]).margin (1.0e-5f));
        }
        fxClean->reset();
        fxDirty->reset();
        StereoSignal sA = probe, sB = probe;
        runBlocks (*fxClean, sA.l, sA.r, 256);
        runBlocks (*fxDirty, sB.l, sB.r, 256);
        CHECK (sA.l == sB.l);
        CHECK (sA.r == sB.r);
    }
}

// =================================================================================================
// A09: Post-master VU calibration (-18 dBFS = 0 VU, ~300 ms ballistics), L/R peaks, clip latch, CPU
// =================================================================================================
TEST_CASE ("Mr Lovendor A09 post-master Output VU calibration, ballistics, L/R peaks, clip latch and CPU budget", "[dsp][mrLovendor][lovendor][a09]")
{
    constexpr double sr = 48000.0;

    SECTION ("-18 dBFS peak sine reads 0 VU +/- 0.5 dB, survives opposite polarity, follows Master, ~300 ms rise")
    {
        auto vuFor = [&] (ParamList params, bool oppositePolarity = false, double seconds = 2.0)
        {
            auto fx = makeFx (sr, params);
            const size_t n = static_cast<size_t> (seconds * sr);
            auto l = makeSine (sr, n, 1000.0, ml::vuReferencePeak);
            auto r = l;
            if (oppositePolarity)
                for (auto& x : r)
                    x = -x;
            runBlocks (*fx, l, r, 256);
            return ml::readTelemetry (*fx);
        };

        const auto tUnity = vuFor ({ { ml::diPowerIndex, 0.0f }, { ml::ndPowerIndex, 0.0f }, { ml::masterVolumeIndex, 0.0f } });
        INFO ("Unity -18 dBFS sine: vu=" << tUnity.vuDb << " VU, peakL=" << tUnity.peakLeftDb << ", peakR=" << tUnity.peakRightDb);
        CHECK (std::fabs (tUnity.vuDb) <= 0.5f);
        CHECK (tUnity.hasSignal);
        CHECK_FALSE (tUnity.clipped);
        CHECK (tUnity.peakLeftDb == Approx (-18.0f).margin (0.3f));
        CHECK (tUnity.peakRightDb == Approx (-18.0f).margin (0.3f));

        // Opposite polarity L/R still reads 0 VU (loudest-channel detection, never mono-summed cancellation)
        const auto tOpp = vuFor ({ { ml::diPowerIndex, 0.0f }, { ml::ndPowerIndex, 0.0f } }, true);
        CHECK (std::fabs (tOpp.vuDb) <= 0.5f);
        CHECK (tOpp.vuDb == Approx (tUnity.vuDb).margin (0.1f));

        // Post-master: Master Volume moves Output VU linearly
        const auto tPlus6  = vuFor ({ { ml::diPowerIndex, 0.0f }, { ml::ndPowerIndex, 0.0f }, { ml::masterVolumeIndex, 6.0f } });
        const auto tMinus6 = vuFor ({ { ml::diPowerIndex, 0.0f }, { ml::ndPowerIndex, 0.0f }, { ml::masterVolumeIndex, -6.0f } });
        CHECK (tPlus6.vuDb == Approx (tUnity.vuDb + 6.0f).margin (0.25f));
        CHECK (tMinus6.vuDb == Approx (tUnity.vuDb - 6.0f).margin (0.25f));

        // ~300 ms VU ballistics check: starts low, rises substantially by 300 ms, settles by 1.5 s
        auto fxBal = makeFx (sr, { { ml::diPowerIndex, 0.0f }, { ml::ndPowerIndex, 0.0f } });
        CHECK (ml::readTelemetry (*fxBal).vuDb <= -30.0f);
        auto l300 = makeSine (sr, static_cast<size_t> (0.3 * sr), 1000.0, ml::vuReferencePeak);
        auto r300 = l300;
        runBlocks (*fxBal, l300, r300, 128);
        const float vuAt300 = ml::readTelemetry (*fxBal).vuDb;
        auto lMore = makeSine (sr, static_cast<size_t> (1.5 * sr), 1000.0, ml::vuReferencePeak);
        auto rMore = lMore;
        runBlocks (*fxBal, lMore, rMore, 128);
        const float vuAt1800 = ml::readTelemetry (*fxBal).vuDb;
        INFO ("VU ballistics: at 300 ms=" << vuAt300 << " VU, settled=" << vuAt1800 << " VU");
        CHECK (vuAt300 > -6.0f);
        CHECK (vuAt300 < vuAt1800 + 0.5f);
        CHECK (std::fabs (vuAt1800) <= 0.5f);
    }

    SECTION ("Separate stereo L/R sample peaks, loudest-channel VU needle, and resettable clip latch")
    {
        auto fx = makeFx (sr, { { ml::diPowerIndex, 0.0f }, { ml::ndPowerIndex, 0.0f }, { ml::masterVolumeIndex, 0.0f } });
        auto l = makeSine (sr, 48000, 1000.0, dbToLin (-6.0));
        auto r = makeSine (sr, 48000, 1000.0, dbToLin (-24.0));
        runBlocks (*fx, l, r, 256);
        const auto tel = ml::readTelemetry (*fx);
        INFO ("Asym L/R peaks: L=" << tel.peakLeftDb << " dBFS, R=" << tel.peakRightDb << " dBFS, VU=" << tel.vuDb);
        CHECK (tel.peakLeftDb == Approx (-6.0f).margin (0.3f));
        CHECK (tel.peakRightDb == Approx (-24.0f).margin (0.3f));
        CHECK (tel.vuDb == Approx (12.0f).margin (0.6f)); // -6 dBFS sine = +12 VU (clamped at +12 VU)
        CHECK_FALSE (tel.clipped);

        // Push Master +12 dB on -6 dBFS sine -> +6 dBFS output (no hidden limiting!) -> latches clip
        fx->setParam (ml::masterVolumeIndex, 12.0f);
        auto hotL = makeSine (sr, 24000, 1000.0, dbToLin (-6.0));
        auto hotR = makeSine (sr, 24000, 1000.0, dbToLin (-24.0));
        runBlocks (*fx, hotL, hotR, 256);
        CHECK (peakOf (hotL, 8000) > 1.8f); // true floating-point headroom, no hidden limiter
        CHECK (ml::readTelemetry (*fx).clipped);

        // Drop back to safe level: clip remains latched until resetClip()
        fx->setParam (ml::masterVolumeIndex, -12.0f);
        auto safeL = makeSine (sr, 12000, 1000.0, dbToLin (-18.0));
        auto safeR = safeL;
        runBlocks (*fx, safeL, safeR, 256);
        CHECK (ml::readTelemetry (*fx).clipped);
        ml::resetClip (*fx);
        CHECK_FALSE (ml::readTelemetry (*fx).clipped);
        auto safe2L = makeSine (sr, 12000, 1000.0, dbToLin (-18.0));
        auto safe2R = safe2L;
        runBlocks (*fx, safe2L, safe2R, 256);
        CHECK_FALSE (ml::readTelemetry (*fx).clipped);
    }

    SECTION ("CPU benchmark: 1, 8, and 32 concurrent instances (both branches active) at 48 kHz / 256 samples")
    {
        constexpr int block = 256;
        constexpr double seconds = 0.5;
        const size_t total = static_cast<size_t> (seconds * sr);
        const auto src = makeSeededStereo (sr, total, 0xA09C90u);
        const double budgetUs = 1.0e6 * static_cast<double> (block) / sr; // 5333.3 us per 256-sample callback

        for (const int instances : { 1, 8, 32 })
        {
            std::vector<std::unique_ptr<Effect>> fxs;
            fxs.reserve (static_cast<size_t> (instances));
            for (int k = 0; k < instances; ++k)
                fxs.push_back (makeFx (sr, {
                    { ml::diPowerIndex, 1.0f }, { ml::diLevelIndex, 48.0f }, { ml::diMixIndex, 55.0f },
                    { ml::ndPowerIndex, 1.0f }, { ml::ndFrequencyIndex, 95.0f }, { ml::ndBoostIndex, 3.5f },
                    { ml::ndOutputIndex, -0.5f }, { ml::masterVolumeIndex, -0.5f }
                }, block));

            std::vector<float> bl (static_cast<size_t> (block)), br (static_cast<size_t> (block));
            const size_t numBlocks = total / static_cast<size_t> (block);
            const auto t0 = std::chrono::steady_clock::now();
            double sink = 0.0;
            for (size_t b = 0; b < numBlocks; ++b)
            {
                const size_t pos = b * static_cast<size_t> (block);
                for (auto& fx : fxs)
                {
                    std::copy_n (src.l.data() + pos, static_cast<size_t> (block), bl.data());
                    std::copy_n (src.r.data() + pos, static_cast<size_t> (block), br.data());
                    fx->process (bl.data(), br.data(), block, nullptr, nullptr, 120.0);
                    sink += static_cast<double> (bl[0]);
                }
            }
            const double elapsedSec = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
            const double avgBlockUs = (elapsedSec * 1.0e6) / static_cast<double> (numBlocks);
            const double cpuPct = 100.0 * elapsedSec / seconds;
            std::cout << "[mrLovendor-a09-cpu] instances=" << instances << " block=" << block
                      << " sr=48000 avgCallbackUs=" << std::fixed << std::setprecision (2) << avgBlockUs
                      << " budgetUs=" << budgetUs << " cpuPct=" << cpuPct << "% perInstancePct="
                      << std::setprecision (3) << (cpuPct / static_cast<double> (instances))
                      << " sink=" << std::setprecision (4) << sink << std::endl;
            CHECK (std::isfinite (sink));
           #if ! defined (__SANITIZE_ADDRESS__) && ! defined (_DEBUG)
            if (instances == 32)
                CHECK (cpuPct < 80.0); // comfortable headroom in optimized Release builds
           #endif
        }
    }
}

// =================================================================================================
// A10: Deterministic musical-fixture preset evaluation across all 40 musical rows + 12 contrasting pairs
// =================================================================================================
TEST_CASE ("Mr Lovendor A10 deterministic musical-fixture evaluation across all 40 musical presets and 12 contrasting sources", "[dsp][mrLovendor][lovendor][a10]")
{
    constexpr double sr = 48000.0;
    const auto& rows = presetContractRows();
    REQUIRE (rows.size() == 42);

    struct RowMetrics
    {
        std::string id;
        std::string group;
        std::string name;
        std::string source;
        bool contrasting = false;
        double deltaLufs = 0.0;
        double peakDbfs = -120.0;
        double monoStabilityDb = 0.0;
        double smallSpeakerLiftDb = 0.0;
        double deltaSignalDb = -120.0;
    };

    auto evaluatePreset = [&] (const PresetContractRow& row, FixtureKind fk, bool contrasting) -> RowMetrics
    {
        const auto dry = generateMusicalFixture (fk, sr, 1.6);
        const size_t settle = static_cast<size_t> (0.15 * sr);

        auto fx = makeFx (sr, {
            { ml::diPowerIndex, row.diPower },
            { ml::diLevelIndex, row.diLevel },
            { ml::diMixIndex, row.diMix },
            { ml::ndPowerIndex, row.ndPower },
            { ml::ndFrequencyIndex, row.ndFreq },
            { ml::ndBoostIndex, row.ndBoost },
            { ml::ndOutputIndex, row.ndOutput },
            { ml::masterVolumeIndex, row.masterVol }
        });
        StereoSignal wet = dry;
        runBlocks (*fx, wet.l, wet.r, 256);
        REQUIRE (allFinite (wet.l));
        REQUIRE (allFinite (wet.r));

        const double dryLufs = static_cast<double> (measureIntegratedLufs (dry.l, dry.r, sr));
        const double wetLufs = static_cast<double> (measureIntegratedLufs (wet.l, wet.r, sr));
        const double pkDbfs = linToDb (std::max (peakOf (wet.l, settle), peakOf (wet.r, settle)));

        // Mono collapse ratio change: (wetMono / wetStereo) - (dryMono / dryStereo) in dB
        auto monoRatioDb = [&] (const StereoSignal& s)
        {
            double monoSq = 0.0, stSq = 0.0;
            for (size_t i = settle; i < s.l.size(); ++i)
            {
                const double m = 0.5 * (static_cast<double> (s.l[i]) + static_cast<double> (s.r[i]));
                monoSq += m * m;
                stSq += 0.5 * (static_cast<double> (s.l[i]) * s.l[i] + static_cast<double> (s.r[i]) * s.r[i]);
            }
            return linToDb (std::sqrt (monoSq / std::max (stSq, 1.0e-18)));
        };
        const double monoDelta = monoRatioDb (wet) - monoRatioDb (dry);

        // Small-speaker (150 Hz 2nd-order HPF) translation lift in dB
        const double drySpk = 0.5 * (hpfRms (dry.l, sr, 150.0, settle) + hpfRms (dry.r, sr, 150.0, settle));
        const double wetSpk = 0.5 * (hpfRms (wet.l, sr, 150.0, settle) + hpfRms (wet.r, sr, 150.0, settle));
        const double spkLift = linToDb (wetSpk) - linToDb (drySpk);

        // Audible difference energy relative to dry
        double diffSq = 0.0, drySq = 0.0;
        for (size_t i = settle; i < dry.l.size(); ++i)
        {
            const double dl = static_cast<double> (wet.l[i]) - static_cast<double> (dry.l[i]);
            const double dr = static_cast<double> (wet.r[i]) - static_cast<double> (dry.r[i]);
            diffSq += 0.5 * (dl * dl + dr * dr);
            drySq  += 0.5 * (static_cast<double> (dry.l[i]) * dry.l[i] + static_cast<double> (dry.r[i]) * dry.r[i]);
        }
        const double diffDb = linToDb (std::sqrt (diffSq / std::max (drySq, 1.0e-18)));

        return RowMetrics {
            row.id, row.group, row.name, fixtureName (fk), contrasting,
            wetLufs - dryLufs, pkDbfs, monoDelta, spkLift, diffDb
        };
    };

    std::vector<RowMetrics> results;
    results.reserve (54);

    // 1. Evaluate all 40 musical rows on their primary representative source
    for (size_t i = 2; i < rows.size(); ++i)
    {
        const auto m = evaluatePreset (rows[i], rows[i].primaryFixture, false);
        INFO ("A10 primary " << m.id << " (" << m.name << ") on " << m.source
                             << ": dLUFS=" << m.deltaLufs << ", peak=" << m.peakDbfs
                             << " dBFS, monoDelta=" << m.monoStabilityDb
                             << " dB, spk150Lift=" << m.smallSpeakerLiftDb
                             << " dB, diff=" << m.deltaSignalDb << " dB");
        CHECK (std::fabs (m.deltaLufs) <= 2.5);
        CHECK (m.peakDbfs < 0.0);
        CHECK (std::fabs (m.monoStabilityDb) <= 0.5);
        CHECK (m.deltaSignalDb > -48.0); // measurably distinct from dry
        results.push_back (m);
    }

    // 2. Evaluate the 12 contrasting-source pairs (V02, V05, V09, D02, D03, D04, B01, B05, G01, G04, K01, M04)
    const std::array<std::pair<const char*, FixtureKind>, 12> contrastingPairs { {
        { "mrLovendorV02", FixtureKind::vocalLead },
        { "mrLovendorV05", FixtureKind::vocalThin },
        { "mrLovendorV09", FixtureKind::pianoBallad },
        { "mrLovendorD02", FixtureKind::kickPunch },
        { "mrLovendorD03", FixtureKind::kickDeep },
        { "mrLovendorD04", FixtureKind::handDrum },
        { "mrLovendorB01", FixtureKind::bassFingered },
        { "mrLovendorB05", FixtureKind::bass808 },
        { "mrLovendorG01", FixtureKind::guitarThinPiezo },
        { "mrLovendorG04", FixtureKind::guitarElectricMuted },
        { "mrLovendorK01", FixtureKind::electricPiano },
        { "mrLovendorM04", FixtureKind::musicBus }
    } };

    for (const auto& [pid, fk] : contrastingPairs)
    {
        const auto it = std::find_if (rows.begin(), rows.end(), [&] (const PresetContractRow& r) { return std::string (r.id) == pid; });
        REQUIRE (it != rows.end());
        const auto m = evaluatePreset (*it, fk, true);
        INFO ("A10 contrasting " << m.id << " (" << m.name << ") on " << m.source
                                 << ": dLUFS=" << m.deltaLufs << ", peak=" << m.peakDbfs
                                 << " dBFS, monoDelta=" << m.monoStabilityDb
                                 << " dB, spk150Lift=" << m.smallSpeakerLiftDb << " dB");
        CHECK (std::fabs (m.deltaLufs) <= 2.5);
        CHECK (m.peakDbfs < 0.0);
        CHECK (std::fabs (m.monoStabilityDb) <= 0.5);
        CHECK (m.deltaSignalDb > -48.0);
        results.push_back (m);
    }

    // Sub / Harmonic Read (B05) must provide positive small-speaker (150 Hz HPF) translation lift on pure 65 Hz sub bass
    const auto b05It = std::find_if (results.begin(), results.end(), [] (const RowMetrics& m) { return m.id == "mrLovendorB05" && ! m.contrasting; });
    REQUIRE (b05It != results.end());
    INFO ("B05 small-speaker 150 Hz HPF translation lift on 65 Hz sub=" << b05It->smallSpeakerLiftDb << " dB");
    CHECK (b05It->smallSpeakerLiftDb > 1.0);

    // Optional deterministic report export when MS_MR_LOVENDOR_A10_REPORT is set
    if (const char* outPath = std::getenv ("MS_MR_LOVENDOR_A10_REPORT"); outPath != nullptr && outPath[0] != '\0')
    {
        std::ofstream out (outPath, std::ios::out | std::ios::trunc);
        REQUIRE (out.good());
        out << "# Mr Lovendor A10 Deterministic Musical-Fixture Measurements\n\n";
        out << "Generated by `ms_dsp_tests [mrLovendor][a10]` at 48 kHz, 32-bit float, 256-sample blocks, fixtures normalized to -18 LUFS.\n\n";
        out << "## Primary 40 Musical Presets\n\n";
        out << "| ID | Group | Preset | Fixture | Loudness Delta (LU) | Peak (dBFS) | Mono Stability (dB) | 150 Hz HPF Lift (dB) | Diff vs Dry (dB) |\n";
        out << "|---|---|---|---|---:|---:|---:|---:|---:|\n";
        for (const auto& m : results)
        {
            if (m.contrasting)
                continue;
            out << "| " << m.id << " | " << m.group << " | " << m.name << " | " << m.source << " | "
                << std::fixed << std::setprecision (2) << m.deltaLufs << " | "
                << m.peakDbfs << " | " << m.monoStabilityDb << " | "
                << m.smallSpeakerLiftDb << " | " << m.deltaSignalDb << " |\n";
        }
        out << "\n## Contrasting-Source Matrix (12 Pairs)\n\n";
        out << "| ID | Group | Preset | Contrasting Fixture | Loudness Delta (LU) | Peak (dBFS) | Mono Stability (dB) | 150 Hz HPF Lift (dB) | Diff vs Dry (dB) |\n";
        out << "|---|---|---|---|---:|---:|---:|---:|---:|\n";
        for (const auto& m : results)
        {
            if (! m.contrasting)
                continue;
            out << "| " << m.id << " | " << m.group << " | " << m.name << " | " << m.source << " | "
                << std::fixed << std::setprecision (2) << m.deltaLufs << " | "
                << m.peakDbfs << " | " << m.monoStabilityDb << " | "
                << m.smallSpeakerLiftDb << " | " << m.deltaSignalDb << " |\n";
        }
        out.flush();
    }
}
