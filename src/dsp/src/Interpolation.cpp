#include "ms/dsp/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::dsp
{
    namespace
    {
        constexpr int sincHalf = 8;                 // taps each side of the read position
        constexpr int sincTaps = 2 * sincHalf;
        constexpr int sincPhases = 512;             // table steps between two samples
        // Cut off a little below the source's Nyquist frequency, so a 48 kHz file played at
        // 44.1 kHz does not fold its top band back into the audible range (0.9 x 24 kHz =
        // 21.6 kHz, under the 22.05 kHz output limit). The cost is a gentle roll-off above
        // about 19 kHz for 44.1 kHz files.
        constexpr double sincCutoff = 0.9;
        constexpr double pi = 3.14159265358979323846;

        using SincTable = std::array<float, (sincPhases + 1) * sincTaps>;

        const SincTable& sincTable() noexcept
        {
            static const SincTable table = []
            {
                SincTable t {};
                for (int phase = 0; phase <= sincPhases; ++phase)
                {
                    const auto frac = static_cast<double> (phase) / sincPhases;
                    double sum = 0.0;
                    for (int k = 0; k < sincTaps; ++k)
                    {
                        // Tap k sits at sample offset (k - sincHalf + 1) from floor(pos).
                        const auto x = static_cast<double> (k - sincHalf + 1) - frac;
                        const auto arg = pi * sincCutoff * x;
                        const auto sinc = std::abs (x) < 1.0e-12 ? 1.0 : std::sin (arg) / arg;
                        // Blackman window over the span of the taps.
                        const auto w = (x + sincHalf) / sincTaps;
                        const auto window = w <= 0.0 || w >= 1.0 ? 0.0
                                          : 0.42 - 0.5 * std::cos (2.0 * pi * w) + 0.08 * std::cos (4.0 * pi * w);
                        const auto value = sincCutoff * sinc * window;
                        t[static_cast<size_t> (phase * sincTaps + k)] = static_cast<float> (value);
                        sum += value;
                    }
                    // Unity gain at DC for every phase, so the level never ripples with position.
                    for (int k = 0; k < sincTaps; ++k)
                        t[static_cast<size_t> (phase * sincTaps + k)] = static_cast<float> (t[static_cast<size_t> (phase * sincTaps + k)] / sum);
                }
                return t;
            }();
            return table;
        }

        inline float sampleAt (const float* src, int frames, std::int64_t i, bool wrap) noexcept
        {
            if (i >= 0 && i < frames)
                return src[i];
            if (! wrap || frames <= 0)
                return 0.0f;
            auto m = i % frames;
            if (m < 0)
                m += frames;
            return src[m];
        }
    }

    const char* resamplingName (Resampling r) noexcept
    {
        switch (r)
        {
            case Resampling::linear: return "Linear (2-point)";
            case Resampling::cubic:  return "Cubic (4-point)";
            case Resampling::sinc:   return "Sinc (16-point)";
        }
        return "Cubic (4-point)";
    }

    Resampling resamplingFromIndex (int index) noexcept
    {
        return index == 0 ? Resampling::linear : index == 2 ? Resampling::sinc : Resampling::cubic;
    }

    void prepareResampling() noexcept
    {
        [[maybe_unused]] const auto& t = sincTable();
    }

    float readAt (const float* src, int frames, double pos, bool wrap, Resampling quality, double rateRatio) noexcept
    {
        if (src == nullptr || frames <= 0)
            return 0.0f;

        // Bit-transparent fast path at exact sample positions when not downsampling (audit H5):
        // avoids unnecessary LPF coloration on 1:1 unity playback (e.g. 48 kHz -> 48 kHz in Sinc mode).
        const bool downsampling = rateRatio > 1.0 + 1.0e-6;
        if (! downsampling)
        {
            const auto nearest = static_cast<std::int64_t> (std::llround (pos));
            if (std::abs (pos - static_cast<double> (nearest)) < 1.0e-6)
                return sampleAt (src, frames, nearest, wrap);
        }

        const auto base = static_cast<std::int64_t> (std::floor (pos));
        const auto frac = pos - static_cast<double> (base);
        const auto f = static_cast<float> (frac);

        switch (quality)
        {
            case Resampling::linear:
            {
                const auto a = sampleAt (src, frames, base, wrap);
                const auto b = sampleAt (src, frames, base + 1, wrap);
                return a + f * (b - a);
            }
            case Resampling::cubic:
            {
                const auto y0 = sampleAt (src, frames, base - 1, wrap);
                const auto y1 = sampleAt (src, frames, base, wrap);
                const auto y2 = sampleAt (src, frames, base + 1, wrap);
                const auto y3 = sampleAt (src, frames, base + 2, wrap);
                // Catmull-Rom form of the 4-point, third-order Hermite interpolator.
                const auto c1 = 0.5f * (y2 - y0);
                const auto c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
                const auto c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                return ((c3 * f + c2) * f + c1) * f + y1;
            }
            case Resampling::sinc:
            {
                const auto first = base - sincHalf + 1;
                const bool inside = first >= 0 && first + sincTaps <= frames;
                // Steep downsampling (e.g. 96 -> 44.1 kHz): scale the sinc cutoff inversely with
                // rateRatio so energy above the target Nyquist does not alias back.
                if (rateRatio > 1.12)
                {
                    const auto cutoff = std::clamp (0.9 / rateRatio, 0.05, sincCutoff);
                    double sum = 0.0, weightSum = 0.0;
                    for (int k = 0; k < sincTaps; ++k)
                    {
                        const auto x = static_cast<double> (k - sincHalf + 1) - frac;
                        const auto arg = pi * cutoff * x;
                        const auto sinc = std::abs (x) < 1.0e-12 ? 1.0 : std::sin (arg) / arg;
                        const auto w = (x + sincHalf) / sincTaps;
                        const auto window = w <= 0.0 || w >= 1.0 ? 0.0
                                          : 0.42 - 0.5 * std::cos (2.0 * pi * w) + 0.08 * std::cos (4.0 * pi * w);
                        const auto coeff = cutoff * sinc * window;
                        const auto s = inside ? src[first + k] : sampleAt (src, frames, first + k, wrap);
                        sum += static_cast<double> (s) * coeff;
                        weightSum += coeff;
                    }
                    return weightSum > 1.0e-12 ? static_cast<float> (sum / weightSum) : 0.0f;
                }
                const auto& table = sincTable();
                const auto exact = frac * sincPhases;
                const auto phase = std::min (static_cast<int> (exact), sincPhases - 1);
                const auto blend = static_cast<float> (exact - phase);
                const auto* lo = table.data() + phase * sincTaps;
                const auto* hi = lo + sincTaps;
                float sum = 0.0f;
                for (int k = 0; k < sincTaps; ++k)
                {
                    const auto s = inside ? src[first + k] : sampleAt (src, frames, first + k, wrap);
                    sum += s * (lo[k] + blend * (hi[k] - lo[k]));
                }
                return sum;
            }
        }
        return 0.0f;
    }
}
