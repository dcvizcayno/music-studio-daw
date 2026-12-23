#include <ms/dsp/Effects.h>
#include <ms/dsp/Loudness.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;

namespace
{
    constexpr double twoPi = 2.0 * std::numbers::pi;

    struct Stereo
    {
        std::vector<float> l, r;
        explicit Stereo (size_t n) : l (n, 0.0f), r (n, 0.0f) {}
    };

    Stereo sine (double sampleRate, double seconds, double freq, float amplitude, double phase = 0.0)
    {
        Stereo s (static_cast<size_t> (sampleRate * seconds));
        for (size_t i = 0; i < s.l.size(); ++i)
            s.l[i] = s.r[i] = amplitude * static_cast<float> (std::sin (twoPi * freq * static_cast<double> (i) / sampleRate + phase));
        return s;
    }

    /** Runs an effect in 512-sample blocks, like an audio callback. */
    void run (Effect& fx, Stereo& s, double bpm = 120.0, const Stereo* key = nullptr)
    {
        for (size_t at = 0; at < s.l.size(); at += 512)
        {
            const auto n = static_cast<int> (std::min<size_t> (512, s.l.size() - at));
            fx.process (s.l.data() + at, s.r.data() + at, n,
                        key ? key->l.data() + at : nullptr, key ? key->r.data() + at : nullptr, bpm);
        }
    }

    float peakDb (const std::vector<float>& x, size_t from = 0)
    {
        float p = 0.0f;
        for (size_t i = from; i < x.size(); ++i) p = std::max (p, std::fabs (x[i]));
        return 20.0f * std::log10 (std::max (p, 1.0e-9f));
    }

    std::unique_ptr<Effect> make (EffectType t, double sr = 48000.0)
    {
        auto fx = createEffect (t);
        fx->prepare (sr, 512);
        return fx;
    }

    void set (Effect& fx, const char* id, float v) { fx.setParam (paramIndex (fx.type(), id), v); }
}

TEST_CASE ("effect catalogue is consistent", "[dsp]")
{
    std::set<std::string> names;
    for (const auto t : allEffectTypes)
    {
        CHECK (effectTypeFromString (toString (t)) == t);
        CHECK (names.insert (toString (t)).second);
        const auto& specs = paramSpecs (t);
        REQUIRE (! specs.empty());
        REQUIRE (specs.size() <= static_cast<size_t> (maxParams));
        std::set<std::string> ids;
        for (const auto& p : specs)
        {
            CHECK (ids.insert (p.id).second);
            CHECK (p.min < p.max);
            CHECK (p.defaultValue >= p.min);
            CHECK (p.defaultValue <= p.max);
        }
    }
    CHECK_FALSE (effectTypeFromString ("fuzz").has_value());
}

TEST_CASE ("parameters are clamped and non-finite values ignored", "[dsp]")
{
    auto fx = make (EffectType::compressor);
    set (*fx, "ratio", 1000.0f);
    CHECK (fx->param (paramIndex (EffectType::compressor, "ratio")) == Approx (20.0f));
    set (*fx, "ratio", std::nanf (""));
    CHECK (fx->param (paramIndex (EffectType::compressor, "ratio")) == Approx (20.0f));
    fx->setParam (99, 1.0f);   // out of range: ignored, no crash
}

TEST_CASE ("every effect stays finite and bounded on noise at 44.1, 48 and 96 kHz", "[dsp]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const auto t : allEffectTypes)
        {
            auto fx = make (t, sr);
            std::mt19937 rng (7);
            std::uniform_real_distribution<float> d (-0.5f, 0.5f);
            Stereo s (static_cast<size_t> (sr));
            for (size_t i = 0; i < s.l.size(); ++i) { s.l[i] = d (rng); s.r[i] = d (rng); }
            run (*fx, s);
            bool finite = true;
            float peak = 0.0f;
            for (size_t i = 0; i < s.l.size(); ++i)
            {
                finite = finite && std::isfinite (s.l[i]) && std::isfinite (s.r[i]);
                peak = std::max ({ peak, std::fabs (s.l[i]), std::fabs (s.r[i]) });
            }
            INFO (toString (t) << " at " << sr);
            CHECK (finite);
            CHECK (peak < 8.0f);
        }
}

TEST_CASE ("limiter never lets a sample past the ceiling", "[dsp]")
{
    auto fx = make (EffectType::limiter);
    set (*fx, "ceiling", -1.0f);
    auto s = sine (48000.0, 1.0, 997.0, 2.0f);   // +6 dBFS in
    for (size_t i = 0; i < s.l.size(); i += 4000) s.l[i] = 4.0f;  // and sharp spikes
    run (*fx, s);
    CHECK (peakDb (s.l) <= -1.0f + 0.01f);
    CHECK (peakDb (s.r) <= -1.0f + 0.01f);
    CHECK (fx->latencySamples() == 72 + 15);   // look-ahead plus the true-peak interpolator's reach
}

TEST_CASE ("limiter holds the true peak, not just the samples, under the ceiling", "[dsp]")
{
    // Found in the stems QA: a -1 dB ceiling gave -0.65 dBTP. A quarter-rate sine at 45 degrees
    // has samples at 0.707 of its peak, so a sample-peak limiter lets the true peak through 3 dB high.
    auto truePeak = [] (const Stereo& s)
    {
        LoudnessMeter m;
        m.prepare (48000.0);
        m.process (s.l.data(), s.r.data(), static_cast<int> (s.l.size()));
        return m.reading().truePeakDb;
    };
    auto quarter = sine (48000.0, 1.0, 12000.0, 2.0f, std::numbers::pi / 4.0);
    REQUIRE (truePeak (quarter) > 5.5f);
    auto fx = make (EffectType::limiter);
    set (*fx, "ceiling", -1.0f);
    run (*fx, quarter);
    CHECK (truePeak (quarter) <= -1.0f + 0.1f);
    CHECK (peakDb (quarter.l) <= -3.5f);   // the samples sit about 3 dB under it

    std::mt19937 rng (11);
    std::uniform_real_distribution<float> d (-1.0f, 1.0f);
    Stereo noise (48000);
    for (size_t i = 0; i < noise.l.size(); ++i) { noise.l[i] = 2.0f * d (rng); noise.r[i] = 2.0f * d (rng); }
    auto again = make (EffectType::limiter);
    set (*again, "ceiling", -1.0f);
    run (*again, noise);
    CHECK (truePeak (noise) <= -1.0f + 0.5f);   // full-band noise: both 4x estimates miss a little near Nyquist
}

TEST_CASE ("compressor settles at threshold plus over divided by ratio", "[dsp]")
{
    auto fx = make (EffectType::compressor);
    set (*fx, "threshold", -18.0f);
    set (*fx, "ratio", 4.0f);
    set (*fx, "knee", 0.0f);
    set (*fx, "attack", 1.0f);
    set (*fx, "release", 200.0f);
    auto s = sine (48000.0, 2.0, 997.0, 0.5f);   // -6 dBFS peak, 12 dB over
    run (*fx, s);
    CHECK (peakDb (s.l, 48000) == Approx (-15.0f).margin (1.0f));
    CHECK (fx->gainReductionDb() < -7.0f);
}

TEST_CASE ("compressor follows its sidechain key", "[dsp]")
{
    auto fx = make (EffectType::compressor);
    set (*fx, "threshold", -30.0f);
    set (*fx, "ratio", 20.0f);
    auto quiet = sine (48000.0, 1.0, 220.0, 0.05f);   // -26 dBFS: barely over on its own
    auto keyed = quiet;
    auto key = sine (48000.0, 1.0, 60.0, 0.9f);       // loud kick-like key
    run (*fx, keyed, 120.0, &key);
    CHECK (peakDb (keyed.l, 24000) < peakDb (quiet.l, 24000) - 10.0f);
}

TEST_CASE ("gate closes below the threshold and opens above it", "[dsp]")
{
    auto fx = make (EffectType::gate);
    set (*fx, "threshold", -40.0f);
    set (*fx, "range", -60.0f);
    auto soft = sine (48000.0, 1.0, 440.0, 0.001f);   // -60 dBFS
    run (*fx, soft);
    CHECK (peakDb (soft.l, 24000) < -100.0f);
    fx->reset();
    auto loud = sine (48000.0, 1.0, 440.0, 0.5f);
    run (*fx, loud);
    CHECK (peakDb (loud.l, 24000) == Approx (-6.02f).margin (0.2f));
}

TEST_CASE ("EQ bell boosts its centre frequency by its gain", "[dsp]")
{
    auto fx = make (EffectType::eq);
    set (*fx, "midFreq", 1000.0f);
    set (*fx, "midGain", 12.0f);
    auto s = sine (48000.0, 1.0, 1000.0, 0.1f);
    run (*fx, s);
    CHECK (peakDb (s.l, 24000) == Approx (-20.0f + 12.0f).margin (0.3f));

    auto flat = make (EffectType::eq);
    auto t = sine (48000.0, 1.0, 1000.0, 0.1f);
    run (*flat, t);
    CHECK (peakDb (t.l, 24000) == Approx (-20.0f).margin (0.05f));
}

TEST_CASE ("delay repeats after its tempo-synced time", "[dsp]")
{
    auto fx = make (EffectType::delay);
    set (*fx, "time", 1.0f);       // one beat at 120 bpm = 0.5 s
    set (*fx, "feedback", 0.0f);
    set (*fx, "mix", 1.0f);
    set (*fx, "tone", 20000.0f);
    Stereo s (48000);
    s.l[0] = s.r[0] = 1.0f;
    run (*fx, s, 120.0);
    const auto it = std::max_element (s.l.begin(), s.l.end(), [] (float a, float b) { return std::fabs (a) < std::fabs (b); });
    CHECK (std::abs (static_cast<int> (it - s.l.begin()) - 24000) <= 3);
}

TEST_CASE ("reverb leaves a decaying tail", "[dsp]")
{
    auto fx = make (EffectType::reverb);
    set (*fx, "mix", 1.0f);
    Stereo s (96000);
    s.l[0] = s.r[0] = 1.0f;
    run (*fx, s);
    CHECK (peakDb (s.l, 24000) > -60.0f);              // still ringing after 0.5 s
    CHECK (peakDb (s.l, 72000) < peakDb (s.l, 24000));  // and decaying
}

TEST_CASE ("loudness of a -20 dBFS 1 kHz stereo sine is -20 LUFS", "[dsp][loudness]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        LoudnessMeter m;
        m.prepare (sr);
        const auto s = sine (sr, 10.0, 997.0, 0.1f);
        m.process (s.l.data(), s.r.data(), static_cast<int> (s.l.size()));
        const auto r = m.reading();
        INFO ("sample rate " << sr);
        CHECK (r.integrated == Approx (-20.0f).margin (0.1f));
        CHECK (r.momentary == Approx (-20.0f).margin (0.1f));
        CHECK (r.shortTerm == Approx (-20.0f).margin (0.1f));
    }
}

TEST_CASE ("one channel at 0 dBFS reads -3.01 LUFS (BS.1770 reference)", "[dsp][loudness]")
{
    LoudnessMeter m;
    m.prepare (48000.0);
    auto s = sine (48000.0, 5.0, 997.0, 1.0f);
    std::fill (s.r.begin(), s.r.end(), 0.0f);
    m.process (s.l.data(), s.r.data(), static_cast<int> (s.l.size()));
    CHECK (m.reading().integrated == Approx (-3.01f).margin (0.1f));
}

TEST_CASE ("integrated loudness ignores passages below the relative gate", "[dsp][loudness]")
{
    LoudnessMeter m;
    m.prepare (48000.0);
    const auto loud = sine (48000.0, 10.0, 997.0, 0.1f);    // -20 LUFS
    const auto soft = sine (48000.0, 10.0, 997.0, 0.001f);  // -60 LUFS, 40 LU below
    m.process (loud.l.data(), loud.r.data(), static_cast<int> (loud.l.size()));
    m.process (soft.l.data(), soft.r.data(), static_cast<int> (soft.l.size()));
    CHECK (m.reading().integrated == Approx (-20.0f).margin (0.15f));
    CHECK (m.reading().momentary == Approx (-60.0f).margin (0.2f));

    m.requestReset();
    m.process (soft.l.data(), soft.r.data(), 4800);
    CHECK (m.reading().truePeakDb < -39.0f);
}

TEST_CASE ("the loudest short-term and momentary values are kept until a reset", "[dsp][loudness]")
{
    LoudnessMeter m;
    m.prepare (48000.0);
    const auto loud = sine (48000.0, 4.0, 997.0, 0.1f);     // -20 LUFS
    const auto soft = sine (48000.0, 6.0, 997.0, 0.01f);    // -40 LUFS

    // One second fills the 400 ms window but not the 3 s one.
    m.process (loud.l.data(), loud.r.data(), 48000);
    CHECK (m.reading().maxMomentary == Approx (-20.0f).margin (0.1f));
    CHECK (m.reading().maxShortTerm == Approx (LoudnessReading::silence));

    m.process (loud.l.data(), loud.r.data(), static_cast<int> (loud.l.size()));
    m.process (soft.l.data(), soft.r.data(), static_cast<int> (soft.l.size()));
    CHECK (m.reading().shortTerm == Approx (-40.0f).margin (0.2f));
    CHECK (m.reading().maxMomentary == Approx (-20.0f).margin (0.1f));
    CHECK (m.reading().maxShortTerm == Approx (-20.0f).margin (0.1f));

    m.requestReset();
    m.process (soft.l.data(), soft.r.data(), static_cast<int> (soft.l.size()));
    CHECK (m.reading().maxMomentary == Approx (-40.0f).margin (0.2f));
    CHECK (m.reading().maxShortTerm == Approx (-40.0f).margin (0.2f));
}

TEST_CASE ("true peak finds the peak between samples", "[dsp][loudness]")
{
    LoudnessMeter m;
    m.prepare (48000.0);
    // fs/4 sine with a 45 degree phase: every sample is at 0.707 of the real peak.
    const auto s = sine (48000.0, 1.0, 12000.0, 0.5f, std::numbers::pi / 4);
    m.process (s.l.data(), s.r.data(), static_cast<int> (s.l.size()));
    CHECK (peakDb (s.l) == Approx (-9.03f).margin (0.05f));
    CHECK (m.reading().truePeakDb == Approx (-6.02f).margin (0.6f));
}

TEST_CASE ("silence reads as the meter floor", "[dsp][loudness]")
{
    LoudnessMeter m;
    m.prepare (48000.0);
    Stereo s (48000);
    m.process (s.l.data(), s.r.data(), 48000);
    CHECK (m.reading().integrated == Approx (LoudnessReading::silence));
    CHECK (m.reading().momentary == Approx (LoudnessReading::silence));
}

TEST_CASE ("loudness range follows EBU Tech 3342 (20 s at -20 then 20 s at -30 LUFS is 10 LU)", "[dsp][loudness]")
{
    LoudnessMeter m;
    m.prepare (48000.0);
    const auto loud = sine (48000.0, 20.0, 997.0, 0.1f);                     // -20 LUFS
    const auto soft = sine (48000.0, 20.0, 997.0, 0.1f / std::sqrt (10.0f));  // -30 LUFS
    m.process (loud.l.data(), loud.r.data(), static_cast<int> (loud.l.size()));
    CHECK (m.reading().range == Approx (0.0f).margin (0.2f));
    m.process (soft.l.data(), soft.r.data(), static_cast<int> (soft.l.size()));
    CHECK (m.reading().range == Approx (10.0f).margin (1.0f));

    m.requestReset();
    m.process (loud.l.data(), loud.r.data(), 4800);
    CHECK (m.reading().range == Approx (0.0f));
}

namespace
{
    double measuredFrequency (const std::vector<float>& x, size_t from, double sampleRate)
    {
        int crossings = 0;
        size_t first = 0, last = 0;
        for (size_t i = from + 1; i < x.size(); ++i)
            if (x[i - 1] <= 0.0f && x[i] > 0.0f)
            {
                if (crossings == 0) first = i;
                last = i;
                ++crossings;
            }
        return crossings > 1 ? (crossings - 1) * sampleRate / static_cast<double> (last - first) : 0.0;
    }

    float rmsOf (const std::vector<float>& x, size_t from)
    {
        double sum = 0.0;
        for (size_t i = from; i < x.size(); ++i) sum += static_cast<double> (x[i]) * x[i];
        return static_cast<float> (std::sqrt (sum / static_cast<double> (x.size() - from)));
    }
}

TEST_CASE ("delay Free time is in milliseconds, Sync follows the tempo", "[dsp][fx]")
{
    auto firstEcho = [] (bool sync, double bpm)
    {
        auto fx = make (EffectType::delay);
        set (*fx, "sync", sync ? 1.0f : 0.0f);
        set (*fx, "freeTime", 250.0f);
        set (*fx, "time", 1.0f);   // a quarter note
        set (*fx, "mix", 1.0f);
        set (*fx, "feedback", 0.0f);
        set (*fx, "tone", 20000.0f);
        Stereo s (48000 * 2);
        s.l[0] = s.r[0] = 1.0f;
        run (*fx, s, bpm);
        size_t at = 0;
        for (size_t i = 1; i < s.l.size(); ++i)
            if (std::fabs (s.l[i]) > std::fabs (s.l[at])) at = i;
        return static_cast<double> (at) / 48.0;   // ms
    };
    CHECK (firstEcho (false, 120.0) == Approx (250.0).margin (1.0));
    CHECK (firstEcho (false, 60.0) == Approx (250.0).margin (1.0));    // free ignores the tempo
    CHECK (firstEcho (true, 120.0) == Approx (500.0).margin (1.0));
    CHECK (firstEcho (true, 60.0) == Approx (1000.0).margin (1.0));
}

TEST_CASE ("low-pass filter cuts highs more than lows and reopens", "[dsp][fx]")
{
    auto level = [] (double freq, float cutoff, bool steep)
    {
        auto fx = make (EffectType::filter);
        set (*fx, "cutoff", cutoff);
        set (*fx, "steep", steep ? 1.0f : 0.0f);
        auto s = sine (48000.0, 0.5, freq, 0.5f);
        run (*fx, s);
        return 20.0f * std::log10 (rmsOf (s.l, 12000) / (0.5f / std::sqrt (2.0f)));
    };
    CHECK (level (100.0, 500.0f, false) > -1.0f);
    CHECK (level (8000.0, 500.0f, false) < -30.0f);
    CHECK (level (8000.0, 500.0f, true) < level (8000.0, 500.0f, false) - 20.0f);
    CHECK (level (8000.0, 20000.0f, false) > -1.0f);   // open: highs come back
}

TEST_CASE ("pitch shifter moves 440 Hz to 880 and 220 Hz", "[dsp][fx]")
{
    for (const auto [semitones, expected] : { std::pair { 12.0f, 880.0 }, std::pair { -12.0f, 220.0 }, std::pair { 0.0f, 440.0 } })
    {
        auto fx = make (EffectType::pitchShift);
        set (*fx, "semitones", semitones);
        auto s = sine (48000.0, 1.0, 440.0, 0.5f);
        run (*fx, s);
        INFO ("semitones " << semitones);
        CHECK (measuredFrequency (s.l, 4800, 48000.0) == Approx (expected).epsilon (0.02));
        CHECK (rmsOf (s.l, 4800) > 0.2f);   // keeps most of the level (window crossfade)
    }
}

TEST_CASE ("phaser colours the sound, feedback deepens it, dry mix is the input", "[dsp][fx]")
{
    auto difference = [] (float mix, float feedback)
    {
        auto fx = make (EffectType::phaser);
        set (*fx, "mix", mix);
        set (*fx, "feedback", feedback);
        auto s = sine (48000.0, 1.0, 700.0, 0.5f);
        const auto dry = s.l;
        run (*fx, s);
        double diff = 0.0;
        for (size_t i = 4800; i < s.l.size(); ++i) diff += std::fabs (s.l[i] - dry[i]);
        return diff / static_cast<double> (s.l.size() - 4800);
    };
    CHECK (difference (0.0f, 0.5f) < 1.0e-6);
    CHECK (difference (1.0f, 0.0f) > 0.02);
    CHECK (difference (1.0f, 0.9f) != Approx (difference (1.0f, 0.0f)).margin (0.005));
}

TEST_CASE ("de-esser turns down loud highs, leaves lows and quiet highs alone", "[dsp][fx]")
{
    auto gainAt = [] (double freq, float amplitude, bool wide = false)
    {
        auto fx = make (EffectType::deEsser);
        set (*fx, "freq", 5000.0f);
        set (*fx, "threshold", -30.0f);
        set (*fx, "range", -10.0f);
        set (*fx, "wide", wide ? 1.0f : 0.0f);
        auto s = sine (48000.0, 0.5, freq, amplitude);
        // RMS, not peak: 8 kHz at 48 kHz samples the peak at a phase the crossover moves.
        const auto dry = rmsOf (s.l, 12000);
        run (*fx, s);
        return 20.0f * std::log10 (rmsOf (s.l, 12000) / dry);
    };
    CHECK (gainAt (8000.0, 0.5f) < -6.0f);                          // loud sibilance: down
    CHECK (gainAt (8000.0, 0.5f) > -10.5f);                         // never past the range
    CHECK (gainAt (8000.0, 0.005f) == Approx (0.0f).margin (0.2f)); // quiet: untouched
    CHECK (gainAt (200.0, 0.5f) == Approx (0.0f).margin (0.2f));    // lows do not trigger it
    // With no reduction the crossover keeps the level flat, also right at its frequency.
    for (const double f : { 1000.0, 5000.0, 8000.0 })
    {
        auto fx = make (EffectType::deEsser);
        set (*fx, "freq", 5000.0f);
        set (*fx, "range", 0.0f);
        auto s = sine (48000.0, 0.3, f, 0.5f);
        const auto dry = rmsOf (s.l, 4800);
        run (*fx, s);
        INFO (f << " Hz");
        CHECK (20.0f * std::log10 (rmsOf (s.l, 4800) / dry) == Approx (0.0f).margin (0.1f));
    }
    CHECK (gainAt (8000.0, 0.5f, true) < -6.0f);                    // whole mode also reduces
}

TEST_CASE ("transient shaper lifts or softens the start of a hit at any level", "[dsp][fx]")
{
    // A decaying 100 Hz hit every quarter second.
    auto hits = [] (float level)
    {
        Stereo s (48000);
        for (size_t i = 0; i < s.l.size(); ++i)
        {
            const auto t = static_cast<double> (i % 12000) / 48000.0;
            s.l[i] = s.r[i] = level * static_cast<float> (std::exp (-t * 20.0) * std::sin (twoPi * 100.0 * t));
        }
        return s;
    };
    auto shape = [&] (float attack, float sustain, float level)
    {
        auto fx = make (EffectType::transientShaper);
        set (*fx, "attack", attack);
        set (*fx, "sustain", sustain);
        auto s = hits (level);
        const auto dry = s;
        run (*fx, s);
        // Start of the last hit (first 5 ms) and its tail (100 to 200 ms), relative to the input.
        auto ratio = [&] (size_t from, size_t to)
        {
            double a = 0.0, b = 0.0;
            for (size_t i = from; i < to; ++i) { a += s.l[i] * s.l[i]; b += dry.l[i] * dry.l[i]; }
            return 10.0 * std::log10 (a / std::max (b, 1.0e-20));
        };
        return std::pair { ratio (36000, 36240), ratio (36000 + 4800, 36000 + 9600) };
    };
    const auto neutral = shape (0.0f, 0.0f, 0.5f);
    CHECK (neutral.first == Approx (0.0).margin (0.01));
    CHECK (neutral.second == Approx (0.0).margin (0.01));
    const auto punch = shape (1.0f, 0.0f, 0.5f);
    CHECK (punch.first > 2.0);
    const auto soft = shape (-1.0f, 0.0f, 0.5f);
    CHECK (soft.first < -2.0);
    const auto longer = shape (0.0f, 1.0f, 0.5f);
    CHECK (longer.second > 2.0);
    const auto shorter = shape (0.0f, -1.0f, 0.5f);
    CHECK (shorter.second < -2.0);
    // Level-independent: a hit 30 dB quieter is shaped the same.
    CHECK (shape (1.0f, 0.0f, 0.016f).first == Approx (punch.first).margin (0.5));
}

TEST_CASE ("soft clipper never passes its ceiling and leaves quiet audio alone", "[dsp][fx]")
{
    auto fx = make (EffectType::softClipper);
    set (*fx, "drive", 12.0f);
    set (*fx, "ceiling", -1.0f);
    auto s = sine (48000.0, 0.2, 100.0, 0.9f);
    run (*fx, s);
    CHECK (peakDb (s.l) <= -1.0f + 1.0e-3f);
    CHECK (fx->gainReductionDb() < -6.0f);

    auto clean = make (EffectType::softClipper);
    set (*clean, "oversample", 0.0f);   // sample for sample; the oversampled path is tested below
    auto q = sine (48000.0, 0.2, 100.0, 0.1f);   // -20 dBFS, below the knee
    const auto dry = q.l;
    run (*clean, q);
    float worst = 0.0f;
    for (size_t i = 0; i < q.l.size(); ++i) worst = std::max (worst, std::fabs (q.l[i] - dry[i]));
    CHECK (worst < 1.0e-6f);

    // Softness 0 is a hard clip at the ceiling; 1 starts rounding at half the ceiling.
    auto hard = make (EffectType::softClipper);
    set (*hard, "oversample", 0.0f);
    set (*hard, "softness", 0.0f);
    set (*hard, "ceiling", 0.0f);
    auto h = sine (48000.0, 0.1, 100.0, 0.9f);
    run (*hard, h);
    CHECK (peakDb (h.l) == Approx (20.0f * std::log10 (0.9f)).margin (0.01f));
}


namespace
{
    /** Level in dB of one frequency in the second half of x (a single-bin DFT). */
    double toneDb (const std::vector<float>& x, double freq, double sr = 48000.0)
    {
        double re = 0.0, im = 0.0;
        const auto start = x.size() / 2;
        for (size_t i = start; i < x.size(); ++i)
        {
            const auto w = 2.0 * std::numbers::pi * freq * static_cast<double> (i) / sr;
            re += x[i] * std::cos (w);
            im -= x[i] * std::sin (w);
        }
        const auto n = static_cast<double> (x.size() - start);
        return 20.0 * std::log10 (std::max (1.0e-12, 2.0 * std::sqrt (re * re + im * im) / n));
    }
}

TEST_CASE ("soft clipper oversampling folds back far less, keeps the ceiling and reports its delay", "[dsp][fx]")
{
    // A 7 kHz tone driven hard: its 5th harmonic (35 kHz) folds back to 13 kHz without oversampling.
    auto run7k = [] (bool oversample, float& peak, int& latency)
    {
        auto fx = make (EffectType::softClipper);
        set (*fx, "drive", 18.0f);
        set (*fx, "ceiling", -1.0f);
        set (*fx, "oversample", oversample ? 1.0f : 0.0f);
        latency = fx->latencySamples();
        auto s = sine (48000.0, 0.25, 7000.0, 0.5f);
        run (*fx, s);
        peak = peakDb (s.l);
        return toneDb (s.l, 13000.0) - toneDb (s.l, 7000.0);
    };
    float peakPlain = 0.0f, peakOver = 0.0f;
    int latencyPlain = -1, latencyOver = -1;
    const auto aliasPlain = run7k (false, peakPlain, latencyPlain);
    const auto aliasOver = run7k (true, peakOver, latencyOver);
    INFO ("fold-back plain " << aliasPlain << " dB, oversampled " << aliasOver << " dB");
    CHECK (aliasPlain > -40.0);
    CHECK (aliasOver < aliasPlain - 15.0);
    CHECK (peakOver <= -1.0f + 1.0e-3f);
    CHECK (latencyPlain == 0);
    CHECK (latencyOver == 16);

    // New soft clippers oversample; quiet audio comes through unchanged, 16 samples later.
    auto fx = make (EffectType::softClipper);
    CHECK (fx->latencySamples() == 16);
    auto q = sine (48000.0, 0.1, 440.0, 0.1f);
    const auto dry = q.l;
    run (*fx, q);
    float worst = 0.0f;
    for (size_t i = 200; i < q.l.size(); ++i)
        worst = std::max (worst, std::fabs (q.l[i] - dry[i - 16]));
    CHECK (worst < 2.0e-3f);
}

TEST_CASE ("Switching the soft clipper's oversampling back on lets no old audio out", "[dsp][fx]")
{
    // Audit L3: the oversampling filters and the dry delay kept audio from before the switch,
    // so turning Oversample on again played a short burst of it (a click).
    auto fx = make (EffectType::softClipper);
    set (*fx, "mix", 0.5f);
    set (*fx, "oversample", 1.0f);
    auto loud = sine (48000.0, 0.05, 440.0, 0.8f);
    run (*fx, loud);
    set (*fx, "oversample", 0.0f);
    auto quiet = sine (48000.0, 0.01, 440.0, 0.0f);
    run (*fx, quiet);
    set (*fx, "oversample", 1.0f);
    auto silence = sine (48000.0, 0.01, 440.0, 0.0f);
    run (*fx, silence);
    float peak = 0.0f;
    for (const auto v : silence.l)
        peak = std::max (peak, std::fabs (v));
    CHECK (peak < 1.0e-6f);
}

TEST_CASE ("Level and mix changes glide instead of stepping", "[dsp][fx]")
{
    // Audit L4: output, gain and mix changed in one step per block, so fast automation zippered.
    struct Case { EffectType type; const char* id; float from, to; const char* off = nullptr; };
    const Case cases[] {
        { EffectType::saturator, "output", 0.0f, -12.0f, "drive" },
        { EffectType::softClipper, "output", 0.0f, -12.0f },
        { EffectType::fetCompressor, "output", 0.0f, -12.0f, "compress" },
        { EffectType::optoLeveler, "gain", 40.0f, 16.0f },   // makeup 0 dB to -12 dB
        { EffectType::studioEq, "output", 0.0f, -12.0f },
    };
    constexpr double sr = 48000.0;
    constexpr int before = 480 * 10 + 120;   // ends on a peak of the 100 Hz sine: a step would show most
    constexpr int after = 4800;
    for (const auto& c : cases)
    {
        INFO (toString (c.type));
        auto fx = make (c.type, sr);
        if (c.off != nullptr)
            set (*fx, c.off, 0.0f);
        set (*fx, c.id, c.from);
        auto s = sine (sr, (before + after) / sr + 0.001, 100.0, 0.05f);
        auto process = [&] (int from, int count) {
            for (int at = from; at < from + count; at += 512)
                fx->process (s.l.data() + at, s.r.data() + at, std::min (512, from + count - at), nullptr, nullptr, 120.0);
        };
        process (0, before);
        set (*fx, c.id, c.to);
        process (before, after);

        auto biggestJump = [&] (int from, int to) {
            float j = 0.0f;
            for (int i = from + 1; i < to; ++i)
                j = std::max (j, std::fabs (s.l[static_cast<size_t> (i)] - s.l[static_cast<size_t> (i - 1)]));
            return j;
        };
        const auto steady = biggestJump (before - 960, before);
        CHECK (biggestJump (before - 1, before + 240) <= steady * 1.5f);
        // And it gets there: the last 20 ms are 12 dB below the 20 ms before the change.
        const auto peak = [&] (int from, int to) {
            float p = 0.0f;
            for (int i = from; i < to; ++i) p = std::max (p, std::fabs (s.l[static_cast<size_t> (i)]));
            return 20.0f * std::log10 (std::max (p, 1.0e-9f));
        };
        CHECK (peak (before + after - 960, before + after) - peak (before - 960, before) == Catch::Approx (-12.0f).margin (0.5f));
    }
}

TEST_CASE ("Saturator 4x oversampling crushes high-frequency aliasing and reports latency (ADR-0127)", "[dsp][fx]")
{
    auto run10k = [] (bool oversample, int& latency)
    {
        auto fx = make (EffectType::saturator);
        set (*fx, "drive", 12.0f);
        set (*fx, "tone", 20000.0f);
        set (*fx, "output", 0.0f);
        set (*fx, "mix", 1.0f);
        set (*fx, "oversample", oversample ? 1.0f : 0.0f);
        latency = fx->latencySamples();
        auto s = sine (48000.0, 0.25, 10000.0, 0.5f);
        run (*fx, s);
        return toneDb (s.l, 18000.0) - toneDb (s.l, 10000.0);
    };
    int latPlain = -1, latOver = -1;
    const auto aliasPlain = run10k (false, latPlain);
    const auto aliasOver = run10k (true, latOver);
    INFO ("Saturator 18 kHz fold-back plain=" << aliasPlain << " dB, 4x=" << aliasOver << " dB");
    CHECK (latPlain == 0);
    CHECK (latOver == 16);
    CHECK (aliasOver < aliasPlain - 35.0);
}

TEST_CASE ("Limiter attack ramps smoothly across lookahead without overshooting ceiling (ADR-0127)", "[dsp][fx]")
{
    auto fx = make (EffectType::limiter, 48000.0);
    set (*fx, "ceiling", -1.0f);
    set (*fx, "gain", 0.0f);
    set (*fx, "release", 60.0f);

    // Steady 0.4 DC signal with a loud 3.0 burst starting at sample 1200 (exits limiter at 1287).
    // In the lookahead region before sample 1287, a 1-sample attack slammed gain from 1.0 -> 0.30
    // instantaneously (~0.28 step = -11 dBFS). The 1.5 ms lookahead ramp keeps each step < 0.006.
    Stereo dc (4800);
    for (size_t i = 0; i < dc.l.size(); ++i)
        dc.l[i] = dc.r[i] = (i >= 1200 && i < 1600) ? 3.0f : 0.4f;
    run (*fx, dc);
    CHECK (peakDb (dc.l) <= -1.0f + 0.02f);
    float preBurstJump = 0.0f;
    for (size_t i = 1150; i < 1285; ++i)
        preBurstJump = std::max (preBurstJump, std::fabs (dc.l[i] - dc.l[i - 1]));
    INFO ("Limiter lookahead preBurstJump=" << preBurstJump);
    CHECK (preBurstJump < 0.008f);   // < -42 dBFS smooth lookahead ramp (was ~0.28 / -11 dBFS)

    // Smooth zero-crossing burst on a 100 Hz sine (zero input discontinuity): ceiling + smooth everywhere.
    fx->reset();
    Stereo s (4800);
    for (size_t i = 0; i < s.l.size(); ++i)
    {
        // 960 is an exact zero crossing of 100 Hz @ 48 kHz (2 full cycles).
        const float amp = (i >= 960 && i < 1440) ? 3.0f : 0.25f;
        s.l[i] = s.r[i] = amp * static_cast<float> (std::sin (twoPi * 100.0 * static_cast<double> (i) / 48000.0));
    }
    run (*fx, s);
    CHECK (peakDb (s.l) <= -1.0f + 0.02f);
    float maxSineJump = 0.0f;
    for (size_t i = 200; i < 2000; ++i)
        maxSineJump = std::max (maxSineJump, std::fabs (s.l[i] - s.l[i - 1]));
    INFO ("Limiter zero-crossing sine maxJump=" << maxSineJump);
    CHECK (maxSineJump < 0.045f);
}

TEST_CASE ("Compressor mix glides smoothly without a step discontinuity (ADR-0127)", "[dsp][fx]")
{
    constexpr double sr = 48000.0;
    auto fx = make (EffectType::compressor, sr);
    set (*fx, "threshold", -36.0f);
    set (*fx, "ratio", 20.0f);
    set (*fx, "attack", 0.5f);
    set (*fx, "mix", 0.0f);

    constexpr int before = 480 * 10 + 120, after = 4800;
    auto s = sine (sr, (before + after) / sr + 0.001, 100.0, 0.5f);
    auto process = [&] (int from, int count) {
        for (int at = from; at < from + count; at += 512)
            fx->process (s.l.data() + at, s.r.data() + at, std::min (512, from + count - at), nullptr, nullptr, 120.0);
    };
    process (0, before);
    set (*fx, "mix", 1.0f);
    process (before, after);

    auto biggestJump = [&] (int from, int to) {
        float j = 0.0f;
        for (int i = from + 1; i < to; ++i)
            j = std::max (j, std::fabs (s.l[static_cast<size_t> (i)] - s.l[static_cast<size_t> (i - 1)]));
        return j;
    };
    const auto steady = biggestJump (before - 960, before);
    CHECK (biggestJump (before - 1, before + 240) <= steady * 1.6f);
}
