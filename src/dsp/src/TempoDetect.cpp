#include "ms/dsp/TempoDetect.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace ms::dsp::tempo
{
    namespace
    {
        /** One-pole low and high split of a sample: the onset envelope uses the energy of the
            low band (kick, bass) and of the rest (snare, hats, strums) separately, so a steady
            bass note does not hide the hits above it. */
        struct Split
        {
            explicit Split (double sampleRate) : a (static_cast<float> (std::exp (-2.0 * 3.14159265358979 * 200.0 / sampleRate))) {}
            void process (float x, float& low, float& high) noexcept
            {
                state = a * state + (1.0f - a) * x;
                low = state;
                high = x - state;
            }
            float a, state = 0.0f;
        };

        /** Perceptual weight of a tempo: 1 around 120 BPM, gently less toward the edges. */
        double weight (double bpm) noexcept
        {
            const auto octaves = std::log2 (bpm / 120.0);
            return std::exp (-0.5 * (octaves / 0.9) * (octaves / 0.9));
        }
    }

    std::vector<float> onsetEnvelope (const float* mono, std::size_t frames, double sampleRate, double& hopSeconds)
    {
        std::vector<float> env;
        if (mono == nullptr || frames == 0 || sampleRate <= 0.0)
            return env;
        const auto hop = std::max<std::size_t> (64, static_cast<std::size_t> (sampleRate * 0.0058));   // about 5.8 ms
        hopSeconds = static_cast<double> (hop) / sampleRate;
        Split split (sampleRate);
        double prevLow = 0.0, prevHigh = 0.0;
        env.reserve (frames / hop + 1);
        for (std::size_t start = 0; start + hop <= frames; start += hop)
        {
            double eLow = 0.0, eHigh = 0.0;
            for (std::size_t i = start; i < start + hop; ++i)
            {
                float low = 0.0f, high = 0.0f;
                split.process (mono[i], low, high);
                eLow += static_cast<double> (low) * low;
                eHigh += static_cast<double> (high) * high;
            }
            // Log energy, so quiet and loud hits count alike; only rises are onsets.
            const auto lLow = std::log1p (1000.0 * eLow / static_cast<double> (hop));
            const auto lHigh = std::log1p (1000.0 * eHigh / static_cast<double> (hop));
            const auto rise = std::max (0.0, lLow - prevLow) + std::max (0.0, lHigh - prevHigh);
            prevLow = lLow;
            prevHigh = lHigh;
            env.push_back (static_cast<float> (rise));
        }
        // Remove the slow trend (a moving average over about 0.5 s) and keep what stands above it.
        const auto window = std::max<std::size_t> (3, static_cast<std::size_t> (0.5 / hopSeconds));
        std::vector<float> out (env.size(), 0.0f);
        double sum = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 0; i < env.size(); ++i)
        {
            sum += env[i];
            ++count;
            if (count > window)
            {
                sum -= env[i - window];
                --count;
            }
            out[i] = std::max (0.0f, env[i] - static_cast<float> (sum / static_cast<double> (count)));
        }
        return out;
    }

    Estimate detect (const float* mono, std::size_t frames, double sampleRate, double maxSeconds)
    {
        Estimate result;
        if (sampleRate <= 0.0)
            return result;
        frames = std::min (frames, static_cast<std::size_t> (std::max (0.0, maxSeconds) * sampleRate));
        if (static_cast<double> (frames) < 4.0 * sampleRate)
            return result;

        double hopSeconds = 0.0;
        const auto env = onsetEnvelope (mono, frames, sampleRate, hopSeconds);
        if (env.size() < 16 || hopSeconds <= 0.0)
            return result;

        // Autocorrelation over the lags of minBpm..maxBpm (and up to twice the longest lag, for
        // the half-tempo check).
        const auto lagFor = [hopSeconds] (double bpm) { return 60.0 / (bpm * hopSeconds); };
        const auto minLag = static_cast<std::size_t> (std::floor (lagFor (maxBpm)));
        const auto maxLag = std::min (env.size() / 2, static_cast<std::size_t> (std::ceil (lagFor (minBpm / 2.0))));
        if (maxLag <= minLag + 2)
            return result;
        std::vector<double> ac (maxLag + 2, 0.0);
        for (std::size_t lag = minLag; lag <= maxLag + 1 && lag < env.size(); ++lag)
        {
            double s = 0.0;
            for (std::size_t i = lag; i < env.size(); ++i)
                s += static_cast<double> (env[i]) * env[i - lag];
            ac[lag] = s / static_cast<double> (env.size() - lag);
        }
        // Score of a tempo: its lag plus its multiples (a beat repeats at 2 and 4 beats too),
        // interpolated between whole lags.
        const auto at = [&ac] (double lag)
        {
            const auto i = static_cast<std::size_t> (lag);
            if (i + 1 >= ac.size())
                return 0.0;
            const auto f = lag - static_cast<double> (i);
            return ac[i] * (1.0 - f) + ac[i + 1] * f;
        };
        const auto score = [&] (double bpm)
        {
            const auto lag = lagFor (bpm);
            auto s = at (lag);
            if (lag * 2.0 < static_cast<double> (ac.size() - 1))
                s += 0.5 * at (lag * 2.0);
            return s;
        };

        double best = 0.0, bestScore = -1.0, total = 0.0;
        int n = 0;
        for (double bpm = minBpm; bpm <= maxBpm; bpm += 0.25)
        {
            const auto s = score (bpm);
            total += s;
            ++n;
            const auto w = s * weight (bpm);
            if (w > bestScore)
            {
                bestScore = w;
                best = bpm;
            }
        }
        if (best <= 0.0 || bestScore <= 0.0)
            return result;

        // Refine around the winner in 0.02 BPM steps.
        for (double bpm = best - 0.5; bpm <= best + 0.5; bpm += 0.02)
            if (bpm >= minBpm && bpm <= maxBpm && score (bpm) * weight (bpm) > bestScore)
            {
                bestScore = score (bpm) * weight (bpm);
                best = bpm;
            }

        // Half and double: take the other when it scores clearly better without the weighting.
        const auto raw = score (best);
        for (const auto factor : { 2.0, 0.5 })
        {
            const auto other = best * factor;
            if (other >= minBpm && other <= maxBpm && score (other) > raw * 1.35)
                best = other;
        }

        const auto mean = total / std::max (1, n);
        result.bpm = tidy (best);
        result.confidence = mean > 0.0 ? std::clamp ((score (best) / mean - 1.0) / 3.0, 0.0, 1.0) : 0.0;
        for (const auto factor : { 2.0, 0.5, 1.5, 2.0 / 3.0 })
            if (const auto other = best * factor; other >= 40.0 && other <= 300.0)
                result.alternatives.push_back (tidy (other));
        return result;
    }

    double tidy (double bpm) noexcept
    {
        if (bpm <= 0.0)
            return 0.0;
        const auto whole = std::round (bpm);
        return std::abs (bpm - whole) <= 0.15 ? whole : std::round (bpm * 10.0) / 10.0;
    }

    bool differsFromSong (const Estimate& e, double songBpm, double tolerance) noexcept
    {
        if (e.bpm <= 0.0 || songBpm <= 0.0)
            return false;
        for (const auto factor : { 1.0, 0.5, 2.0 })
            if (std::abs (e.bpm * factor - songBpm) <= tolerance)
                return false;
        return true;
    }
}
