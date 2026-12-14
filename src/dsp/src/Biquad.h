#pragma once

#include <cmath>
#include <numbers>

namespace ms::dsp::detail
{
    // RBJ audio EQ cookbook biquads, transposed direct form II, double state.
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        double z1 = 0, z2 = 0;

        float run (float in) noexcept
        {
            const double x = std::isfinite (in) ? static_cast<double> (in) : 0.0;
            const double y = b0 * x + z1;
            if (! std::isfinite (y))
            {
                z1 = z2 = 0.0;
                return 0.0f;
            }
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return static_cast<float> (y);
        }
        void clear() noexcept { z1 = z2 = 0.0; }

        void set (double nb0, double nb1, double nb2, double na0, double na1, double na2) noexcept
        {
            b0 = nb0 / na0; b1 = nb1 / na0; b2 = nb2 / na0; a1 = na1 / na0; a2 = na2 / na0;
        }
        void identity() noexcept { set (1, 0, 0, 1, 0, 0); }

        void lowPass (double sr, double f, double q) noexcept
        {
            const auto w = 2 * std::numbers::pi * f / sr, c = std::cos (w), alpha = std::sin (w) / (2 * q);
            set ((1 - c) / 2, 1 - c, (1 - c) / 2, 1 + alpha, -2 * c, 1 - alpha);
        }
        void highPass (double sr, double f, double q) noexcept
        {
            const auto w = 2 * std::numbers::pi * f / sr, c = std::cos (w), alpha = std::sin (w) / (2 * q);
            set ((1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + alpha, -2 * c, 1 - alpha);
        }
        /** Band-pass with 0 dB at the centre (constant peak gain). */
        void bandPass (double sr, double f, double q) noexcept
        {
            const auto w = 2 * std::numbers::pi * f / sr, c = std::cos (w), alpha = std::sin (w) / (2 * q);
            set (alpha, 0, -alpha, 1 + alpha, -2 * c, 1 - alpha);
        }
        /** A notch: full cut at f, width from q. */
        void notch (double sr, double f, double q) noexcept
        {
            const auto w = 2 * std::numbers::pi * f / sr, c = std::cos (w), alpha = std::sin (w) / (2 * q);
            set (1, -2 * c, 1, 1 + alpha, -2 * c, 1 - alpha);
        }
        void peak (double sr, double f, double q, double db) noexcept
        {
            const auto A = std::pow (10.0, db / 40.0), w = 2 * std::numbers::pi * f / sr, c = std::cos (w), alpha = std::sin (w) / (2 * q);
            set (1 + alpha * A, -2 * c, 1 - alpha * A, 1 + alpha / A, -2 * c, 1 - alpha / A);
        }
        void lowShelf (double sr, double f, double db) noexcept
        {
            const auto A = std::pow (10.0, db / 40.0), w = 2 * std::numbers::pi * f / sr, c = std::cos (w);
            const auto alpha = std::sin (w) / 2 * std::sqrt (2.0), sa = 2 * std::sqrt (A) * alpha;
            set (A * ((A + 1) - (A - 1) * c + sa), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - sa),
                 (A + 1) + (A - 1) * c + sa, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - sa);
        }
        void highShelf (double sr, double f, double db) noexcept
        {
            const auto A = std::pow (10.0, db / 40.0), w = 2 * std::numbers::pi * f / sr, c = std::cos (w);
            const auto alpha = std::sin (w) / 2 * std::sqrt (2.0), sa = 2 * std::sqrt (A) * alpha;
            set (A * ((A + 1) + (A - 1) * c + sa), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - sa),
                 (A + 1) - (A - 1) * c + sa, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - sa);
        }
    };
}
