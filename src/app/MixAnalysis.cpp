#include "MixAnalysis.h"

#include "Export.h"

#include <ms/dsp/Loudness.h>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ms::app::analysis
{
    namespace
    {
        constexpr double tiny = 1.0e-12;

        float toDb (double energy) { return static_cast<float> (10.0 * std::log10 (std::max (tiny, energy))); }

        std::vector<float> monoOf (const Clip& c)
        {
            const auto n = c.audio.getNumSamples();
            std::vector<float> m (static_cast<size_t> (n));
            const auto* l = c.audio.getReadPointer (0);
            const auto* r = c.audio.getReadPointer (c.audio.getNumChannels() > 1 ? 1 : 0);
            for (int i = 0; i < n; ++i)
                m[static_cast<size_t> (i)] = 0.5f * (l[i] + r[i]);
            return m;
        }

        /** The part of `signal` between lowHz and highHz (24 dB/octave Butterworth edges). */
        std::vector<float> bandOf (const std::vector<float>& signal, double sr, double lowHz, double highHz)
        {
            auto out = signal;
            const auto n = static_cast<int> (out.size());
            const auto nyquist = sr * 0.5;
            for (int pass = 0; pass < 2; ++pass)
            {
                if (lowHz > 0.0 && lowHz < nyquist * 0.95)
                {
                    juce::IIRFilter hp;
                    hp.setCoefficients (juce::IIRCoefficients::makeHighPass (sr, lowHz));
                    hp.processSamples (out.data(), n);
                }
                if (highHz < nyquist * 0.95)
                {
                    juce::IIRFilter lp;
                    lp.setCoefficients (juce::IIRCoefficients::makeLowPass (sr, highHz));
                    lp.processSamples (out.data(), n);
                }
            }
            return out;
        }

        double meanSquare (const std::vector<float>& s, size_t from = 0, size_t to = std::string::npos)
        {
            to = std::min (to, s.size());
            if (to <= from) return 0.0;
            double sum = 0.0;
            for (auto i = from; i < to; ++i)
                sum += static_cast<double> (s[i]) * s[i];
            return sum / static_cast<double> (to - from);
        }
    }

    core::Result render (const model::Project& song, std::optional<model::Id> track, double fromBeat, double toBeat,
                         Clip& out, const std::atomic<bool>* cancel)
    {
        auto copy = song;
        if (toBeat < 0.0)
            toBeat = copy.contentEndBeat();
        fromBeat = std::max (0.0, fromBeat);
        if (toBeat <= fromBeat)
            return core::Result::failure ("the range is empty (the song may have no clips yet)");
        const auto seconds = copy.secondsBetween (fromBeat, toBeat);
        if (seconds > maxSeconds)
            return core::Result::failure ("the range is longer than 10 minutes; analyse part of it");

        if (track)
        {
            const auto* t = copy.findTrack (*track);
            if (t == nullptr)
                return core::Result::failure ("no track with that id");
            for (auto& other : copy.tracks)
                other.solo = other.id == *track;
            // Looper pads are not part of a track.
            for (auto& pad : copy.looper.pads)
                pad.gain = 0.0f;
        }

        const auto total = static_cast<int> (std::ceil (seconds * sampleRate));
        out.audio.setSize (2, std::max (1, total));
        out.audio.clear();
        out.sampleRate = sampleRate;
        out.fromBeat = fromBeat;
        out.toBeat = toBeat;

        int written = 0;
        const auto finished = renderSong (copy, fromBeat, toBeat, 0.0, sampleRate, [&] (juce::AudioBuffer<float>& b, int n)
        {
            const auto take = std::min (n, total - written);
            for (int ch = 0; ch < 2 && take > 0; ++ch)
                out.audio.copyFrom (ch, written, b, ch, 0, take);
            written += std::max (0, take);
            return ! (cancel != nullptr && cancel->load()) && written < total;
        });
        if (! finished && cancel != nullptr && cancel->load())
            return core::Result::failure ("cancelled by the user");
        return core::Result::success();
    }

    Levels levels (const Clip& c)
    {
        Levels v;
        const auto n = c.audio.getNumSamples();
        v.seconds = n / c.sampleRate;
        if (n <= 0)
            return v;

        double sum = 0.0;
        float peak = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto* d = c.audio.getReadPointer (ch);
            for (int i = 0; i < n; ++i)
            {
                sum += static_cast<double> (d[i]) * d[i];
                peak = std::max (peak, std::abs (d[i]));
            }
        }
        v.peakDbfs = juce::Decibels::gainToDecibels (peak, -120.0f);
        v.rmsDbfs = toDb (sum / (2.0 * n));
        v.crestDb = v.peakDbfs - v.rmsDbfs;

        dsp::LoudnessMeter meter;
        meter.prepare (c.sampleRate);
        constexpr int block = 512;
        for (int i = 0; i < n; i += block)
            meter.process (c.audio.getReadPointer (0) + i, c.audio.getReadPointer (1) + i, std::min (block, n - i));
        const auto r = meter.reading();
        v.integratedLufs = r.integrated;
        v.truePeakDbtp = r.truePeakDb;
        v.loudnessRange = r.range;
        return v;
    }

    std::vector<Band> frequencyBalance (const Clip& c)
    {
        std::vector<Band> bands {
            { "sub", 20.0, 60.0 }, { "bass", 60.0, 250.0 }, { "low mids", 250.0, 500.0 },
            { "mids", 500.0, 2000.0 }, { "high mids", 2000.0, 6000.0 }, { "air", 6000.0, 20000.0 },
        };
        const auto mono = monoOf (c);
        double total = 0.0;
        std::vector<double> energy;
        for (auto& b : bands)
        {
            const auto e = meanSquare (bandOf (mono, c.sampleRate, b.lowHz, b.highHz));
            energy.push_back (e);
            total += e;
            b.db = toDb (e);
        }
        for (size_t i = 0; i < bands.size(); ++i)
            bands[i].share = total > tiny ? static_cast<float> (energy[i] / total) : 0.0f;
        return bands;
    }

    Stereo stereoImage (const Clip& c)
    {
        Stereo s;
        const auto n = c.audio.getNumSamples();
        const auto* l = c.audio.getReadPointer (0);
        const auto* r = c.audio.getReadPointer (1);
        double ll = 0.0, rr = 0.0, lr = 0.0, mid = 0.0, side = 0.0;
        for (int i = 0; i < n; ++i)
        {
            ll += static_cast<double> (l[i]) * l[i];
            rr += static_cast<double> (r[i]) * r[i];
            lr += static_cast<double> (l[i]) * r[i];
            const auto m = 0.5 * (l[i] + r[i]), d = 0.5 * (l[i] - r[i]);
            mid += m * m;
            side += d * d;
        }
        if (ll + rr < tiny * n || n == 0)
            return s;
        s.silent = false;
        s.correlation = static_cast<float> (lr / std::sqrt (std::max (tiny, ll * rr)));
        s.width = static_cast<float> (side / std::max (tiny, mid + side));
        s.balanceDb = toDb (rr) - toDb (ll);
        s.monoLossDb = toDb ((ll + rr) * 0.5) - toDb (mid);
        return s;
    }

    Transients transients (const Clip& c, float sensitivityDb)
    {
        Transients t;
        t.sensitivityDb = sensitivityDb;
        const auto mono = monoOf (c);
        const auto hop = static_cast<size_t> (c.sampleRate * 0.005);    // 5 ms
        const auto window = static_cast<size_t> (c.sampleRate * 0.010); // 10 ms
        if (hop == 0 || mono.size() < window)
            return t;

        std::vector<float> env;
        for (size_t i = 0; i + window <= mono.size(); i += hop)
            env.push_back (toDb (meanSquare (mono, i, i + window)));

        const size_t lookBack = 6;   // 30 ms
        double last = -1.0;
        for (size_t i = 0; i < env.size(); ++i)
        {
            float floor = -120.0f;   // before the clip starts: silence
            if (i > 0)
            {
                floor = env[i - 1];
                for (size_t k = i >= lookBack ? i - lookBack : 0; k < i; ++k)
                    floor = std::min (floor, env[k]);
            }
            if (env[i] <= -50.0f || env[i] - floor < sensitivityDb)
                continue;

            // The attack is where the window first reaches half its peak.
            const auto start = i * hop, end = std::min (mono.size(), start + window);
            float peak = 0.0f;
            for (auto k = start; k < end; ++k) peak = std::max (peak, std::abs (mono[k]));
            auto onset = start;
            while (onset < end && std::abs (mono[onset]) < 0.5f * peak) ++onset;
            const auto at = static_cast<double> (onset) / c.sampleRate;
            if (last < 0.0 || at - last >= 0.06)
            {
                t.seconds.push_back (at);
                last = at;
            }
        }
        return t;
    }

    Masking masking (const Clip& a, const Clip& b)
    {
        Masking m;
        const auto monoA = monoOf (a), monoB = monoOf (b);
        const auto n = std::min (monoA.size(), monoB.size());
        const auto frame = static_cast<size_t> (a.sampleRate * 0.1);   // 100 ms
        if (n < frame || frame == 0)
            return m;

        double weighted = 0.0, weights = 0.0;
        for (double low = 20.0; low < 16000.0; low *= 2.0)
        {
            const auto high = std::min (low * 2.0, 20000.0);
            const auto bandA = bandOf (monoA, a.sampleRate, low, high);
            const auto bandB = bandOf (monoB, b.sampleRate, low, high);
            Overlap o;
            o.lowHz = low;
            o.highHz = high;
            o.aDb = toDb (meanSquare (bandA, 0, n));
            o.bDb = toDb (meanSquare (bandB, 0, n));

            int frames = 0, both = 0;
            double shared = 0.0;
            for (size_t i = 0; i + frame <= n; i += frame, ++frames)
            {
                const auto ea = meanSquare (bandA, i, i + frame), eb = meanSquare (bandB, i, i + frame);
                const auto da = toDb (ea), db = toDb (eb);
                if (da > -60.0f && db > -60.0f && std::abs (da - db) <= 10.0f)
                {
                    ++both;
                    shared += std::min (ea, eb);
                }
            }
            o.overlap = frames > 0 ? static_cast<float> (both) / static_cast<float> (frames) : 0.0f;
            const auto bandEnergy = meanSquare (bandA, 0, n) + meanSquare (bandB, 0, n);
            weighted += o.overlap * bandEnergy;
            weights += bandEnergy;
            m.bands.push_back (o);
            juce::ignoreUnused (shared);
        }
        m.score = weights > tiny ? static_cast<float> (weighted / weights) : 0.0f;
        return m;
    }
}
