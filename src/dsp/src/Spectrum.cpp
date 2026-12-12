#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace ms::dsp::spectrum
{
    void fft (std::vector<float>& x, int n)
    {
        if (n < 2 || (n & (n - 1)) != 0 || static_cast<int> (x.size()) < 2 * n)
            return;
        // Bit reversal.
        for (int i = 1, j = 0; i < n; ++i)
        {
            int bit = n >> 1;
            for (; (j & bit) != 0; bit >>= 1)
                j ^= bit;
            j ^= bit;
            if (i < j)
            {
                std::swap (x[static_cast<size_t> (2 * i)], x[static_cast<size_t> (2 * j)]);
                std::swap (x[static_cast<size_t> (2 * i + 1)], x[static_cast<size_t> (2 * j + 1)]);
            }
        }
        for (int len = 2; len <= n; len <<= 1)
        {
            const auto angle = -2.0 * std::numbers::pi / len;
            const double wr = std::cos (angle), wi = std::sin (angle);
            for (int i = 0; i < n; i += len)
            {
                double cr = 1.0, ci = 0.0;
                for (int k = 0; k < len / 2; ++k)
                {
                    const auto a = static_cast<size_t> (2 * (i + k)), b = static_cast<size_t> (2 * (i + k + len / 2));
                    const auto tr = x[b] * cr - x[b + 1] * ci;
                    const auto ti = x[b] * ci + x[b + 1] * cr;
                    x[b] = static_cast<float> (x[a] - tr);
                    x[b + 1] = static_cast<float> (x[a + 1] - ti);
                    x[a] = static_cast<float> (x[a] + tr);
                    x[a + 1] = static_cast<float> (x[a + 1] + ti);
                    const auto nr = cr * wr - ci * wi;
                    ci = cr * wi + ci * wr;
                    cr = nr;
                }
            }
        }
    }

    std::vector<float> binLevels (const std::vector<float>& mono)
    {
        constexpr int n = fftSize;
        std::vector<float> buffer (static_cast<size_t> (2 * n), 0.0f);
        const auto count = std::min<int> (n, static_cast<int> (mono.size()));
        const auto start = static_cast<int> (mono.size()) - count;
        double windowSum = 0.0;
        for (int i = 0; i < n; ++i)
            windowSum += 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / (n - 1));
        for (int i = 0; i < count; ++i)
        {
            const auto at = n - count + i;
            const auto w = 0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * at / (n - 1));
            buffer[static_cast<size_t> (2 * at)] = static_cast<float> (mono[static_cast<size_t> (start + i)] * w);
        }
        fft (buffer, n);
        std::vector<float> out (static_cast<size_t> (n / 2 + 1));
        for (size_t k = 0; k < out.size(); ++k)
        {
            const auto mag = std::hypot (buffer[2 * k], buffer[2 * k + 1]) * 2.0 / windowSum;
            out[k] = static_cast<float> (20.0 * std::log10 (std::max (mag, 1.0e-7)));
        }
        return out;
    }

    double pointFrequency (int i, int points, double lowHz, double highHz) noexcept
    {
        const auto t = points > 1 ? static_cast<double> (i) / (points - 1) : 0.0;
        return lowHz * std::pow (highHz / lowHz, t);
    }

    std::vector<float> logLevels (const std::vector<float>& binDb, double sampleRate, int points, double lowHz, double highHz)
    {
        std::vector<float> out (static_cast<size_t> (std::max (0, points)), -140.0f);
        if (binDb.size() < 2 || sampleRate <= 0.0)
            return out;
        const auto binHz = sampleRate / (2.0 * static_cast<double> (binDb.size() - 1));
        const auto spread = std::pow (2.0, 1.0 / 12.0);   // half of a sixth of an octave each side
        for (int i = 0; i < points; ++i)
        {
            const auto f = pointFrequency (i, points, lowHz, highHz);
            auto lo = static_cast<int> (std::floor (f / spread / binHz));
            auto hi = static_cast<int> (std::ceil (f * spread / binHz));
            lo = std::clamp (lo, 1, static_cast<int> (binDb.size()) - 1);
            hi = std::clamp (hi, lo, static_cast<int> (binDb.size()) - 1);
            float best = -140.0f;
            for (int k = lo; k <= hi; ++k)
                best = std::max (best, binDb[static_cast<size_t> (k)]);
            out[static_cast<size_t> (i)] = best;
        }
        return out;
    }
}
