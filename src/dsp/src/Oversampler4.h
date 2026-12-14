#pragma once

#include <array>
#include <cmath>
#include <numbers>

namespace ms::dsp::detail
{
    /** Four times linear-phase oversampling (ADR-0099): a 65-tap windowed-sinc low-pass
        (Blackman, cut at 90% of the original Nyquist) to go up and the same one to come down.
        The round-trip delay is exactly 32 + 32 samples at 4x = 16 at the song's rate. */
    struct Oversampler4
    {
        static constexpr int factor = 4, taps = 65, latency = (taps - 1) / factor;   // 16
        static constexpr int phaseTaps = (taps + factor - 1) / factor;               // 17

        static const std::array<float, taps>& kernel() noexcept
        {
            static const auto k = []
            {
                std::array<float, taps> h {};
                constexpr double fc = 0.9 * 0.5 / factor;   // cycles per sample at the 4x rate
                double sum = 0.0;
                for (int n = 0; n < taps; ++n)
                {
                    const double m = n - (taps - 1) / 2.0;
                    const double sinc = m == 0.0 ? 2.0 * fc : std::sin (2.0 * std::numbers::pi * fc * m) / (std::numbers::pi * m);
                    const double w = 0.42 - 0.5 * std::cos (2.0 * std::numbers::pi * n / (taps - 1))
                                   + 0.08 * std::cos (4.0 * std::numbers::pi * n / (taps - 1));
                    h[static_cast<size_t> (n)] = static_cast<float> (sinc * w);
                    sum += sinc * w;
                }
                for (auto& v : h)
                    v = static_cast<float> (v / sum);
                return h;
            }();
            return k;
        }

        std::array<float, phaseTaps * 2> up {};   ///< recent input, doubled for contiguous reads
        int upPos = 0;
        std::array<float, taps * 2> down {};      ///< recent 4x samples, doubled
        int downPos = 0;

        void clear() noexcept { up.fill (0.0f); down.fill (0.0f); upPos = downPos = 0; }

        /** One input sample in, four at the 4x rate out. */
        void upsample (float x, float* out) noexcept
        {
            upPos = (upPos + phaseTaps - 1) % phaseTaps;
            up[static_cast<size_t> (upPos)] = up[static_cast<size_t> (upPos + phaseTaps)] = x;
            const auto& h = kernel();
            const float* recent = up.data() + upPos;   // recent[i] = x[m - i]
            for (int p = 0; p < factor; ++p)
            {
                float acc = 0.0f;
                for (int i = 0; factor * i + p < taps; ++i)
                    acc += h[static_cast<size_t> (factor * i + p)] * recent[i];
                out[p] = acc * static_cast<float> (factor);
            }
        }

        /** Four samples at the 4x rate in, one at the song's rate out. */
        float downsample (const float* in) noexcept
        {
            // The output is taken on the first of the four, the one that lines up with an
            // input sample, so the delay is a whole 16 samples.
            const auto& h = kernel();
            float acc = 0.0f;
            for (int p = 0; p < factor; ++p)
            {
                downPos = (downPos + taps - 1) % taps;
                down[static_cast<size_t> (downPos)] = down[static_cast<size_t> (downPos + taps)] = in[p];
                if (p == 0)
                {
                    const float* recent = down.data() + downPos;   // recent[j] = s[k - j]
                    for (int j = 0; j < taps; ++j)
                        acc += h[static_cast<size_t> (j)] * recent[j];
                }
            }
            return acc;
        }
    };
}
