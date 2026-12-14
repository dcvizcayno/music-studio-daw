#pragma once

#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <cstddef>
#include <cmath>
#include <numbers>
#include <vector>

namespace ms::dsp::detail
{
    /** A stereo linear-phase filter (ADR-0108): `Taps` taps designed from a magnitude curve, run by
        uniformly partitioned overlap-save convolution in blocks of `Block`. Left and right go through
        one complex FFT (left real, right imaginary), which works because the filter is real.
        Latency: Taps / 2 + Block. Every buffer is sized in allocate(), never on the audio thread.
        A new design fades in over one block, so moving a band does not click. */
    template <int Taps, int Block>
    class LinearPhaseFir
    {
    public:
        static constexpr int latency = Taps / 2 + Block;
        static constexpr int fftSize = 2 * Block;
        static constexpr int partitions = Taps / Block;
        static constexpr size_t partitionStorageSize = static_cast<size_t> (partitions) * static_cast<size_t> (2 * fftSize);

        void allocate()
        {
            const auto spectrumFloats = static_cast<size_t> (2 * fftSize);
            filter.assign (static_cast<size_t> (partitions) * spectrumFloats, 0.0f);
            previous.assign (filter.size(), 0.0f);
            history.assign (filter.size(), 0.0f);
            frame.assign (spectrumFloats, 0.0f);
            sum.assign (spectrumFloats, 0.0f);
            sumPrevious.assign (spectrumFloats, 0.0f);
            design.assign (static_cast<size_t> (2 * Taps), 0.0f);
            inL.assign (static_cast<size_t> (Block), 0.0f);
            inR = inL; outL = inL; outR = inL;
            lastL = inL; lastR = inL;
            reset();
        }

        [[nodiscard]] bool allocated() const noexcept { return ! filter.empty(); }
        [[nodiscard]] bool hasDesign() const noexcept { return everDesigned; }
        void clearDesign() noexcept { everDesigned = false; fading = false; }

        void reset() noexcept
        {
            std::fill (history.begin(), history.end(), 0.0f);
            for (auto* v : { &inL, &inR, &outL, &outR, &lastL, &lastR })
                std::fill (v->begin(), v->end(), 0.0f);
            pos = 0;
            slot = 0;
        }

        /** Pure off-audio-thread filter design (ADR-0127): computes partitioned FFTs into
            `outPartitions` using caller-owned scratch vectors (no shared state, no allocations). */
        template <typename GainAt>
        static void computePartitions (GainAt&& gainAt, double sampleRate,
                                       std::vector<float>& outPartitions,
                                       std::vector<float>& scratchDesign,
                                       std::vector<float>& scratchFrame) noexcept
        {
            if (outPartitions.size() != partitionStorageSize
                || scratchDesign.size() != static_cast<size_t> (2 * Taps)
                || scratchFrame.size() != static_cast<size_t> (2 * fftSize))
                return;
            // Zero-phase spectrum (real and even), then its impulse: the inverse of a real, even
            // spectrum is the forward transform divided by its length.
            for (int k = 0; k <= Taps / 2; ++k)
            {
                const auto g = static_cast<float> (gainAt (static_cast<double> (k) * sampleRate / Taps));
                scratchDesign[static_cast<size_t> (2 * k)] = g;
                scratchDesign[static_cast<size_t> (2 * k + 1)] = 0.0f;
                if (k > 0 && k < Taps / 2)
                {
                    scratchDesign[static_cast<size_t> (2 * (Taps - k))] = g;
                    scratchDesign[static_cast<size_t> (2 * (Taps - k) + 1)] = 0.0f;
                }
            }
            spectrum::fft (scratchDesign, Taps);
            // Centre the impulse at Taps / 2 and window it (Blackman), so it is causal and smooth.
            for (int p = 0; p < partitions; ++p)
            {
                auto* spec = outPartitions.data() + static_cast<size_t> (p) * static_cast<size_t> (2 * fftSize);
                std::fill (spec, spec + 2 * fftSize, 0.0f);
                for (int i = 0; i < Block; ++i)
                {
                    const auto n = p * Block + i;
                    const auto source = (n - Taps / 2 + Taps) % Taps;
                    const auto t = static_cast<double> (n) / (Taps - 1);
                    const auto window = 0.42 - 0.5 * std::cos (2.0 * std::numbers::pi * t) + 0.08 * std::cos (4.0 * std::numbers::pi * t);
                    spec[2 * i] = static_cast<float> (scratchDesign[static_cast<size_t> (2 * source)] / Taps * window);
                    spec[2 * i + 1] = 0.0f;
                }
                std::copy (spec, spec + 2 * fftSize, scratchFrame.begin());
                spectrum::fft (scratchFrame, fftSize);
                std::copy (scratchFrame.begin(), scratchFrame.end(), spec);
            }
        }

        /** Installs precomputed partitions on the audio thread (fast copy + 1-block crossfade). */
        void installPartitions (const std::vector<float>& newPartitions) noexcept
        {
            if (! allocated() || newPartitions.size() != filter.size())
                return;
            std::copy (filter.begin(), filter.end(), previous.begin());
            std::copy (newPartitions.begin(), newPartitions.end(), filter.begin());
            fading = everDesigned;
            everDesigned = true;
        }

        /** Designs the filter synchronously from `gainAt (hz)` at this sample rate. */
        template <typename GainAt>
        void setResponse (GainAt&& gainAt, double sampleRate) noexcept
        {
            if (! allocated())
                return;
            std::copy (filter.begin(), filter.end(), previous.begin());
            computePartitions (std::forward<GainAt> (gainAt), sampleRate, filter, design, frame);
            fading = everDesigned;
            everDesigned = true;
        }

        /** In place; each call may be any length. */
        void process (float* l, float* r, int n) noexcept
        {
            for (int i = 0; i < n; ++i)
            {
                const auto k = static_cast<size_t> (pos);
                inL[k] = l[i];
                inR[k] = r[i];
                l[i] = outL[k];
                r[i] = outR[k];
                if (++pos == Block)
                {
                    pos = 0;
                    runBlock();
                }
            }
        }

    private:
        void runBlock() noexcept
        {
            // The frame is the last block and this one, left in the real part and right in the imaginary.
            for (int i = 0; i < Block; ++i)
            {
                frame[static_cast<size_t> (2 * i)] = lastL[static_cast<size_t> (i)];
                frame[static_cast<size_t> (2 * i + 1)] = lastR[static_cast<size_t> (i)];
                frame[static_cast<size_t> (2 * (Block + i))] = inL[static_cast<size_t> (i)];
                frame[static_cast<size_t> (2 * (Block + i) + 1)] = inR[static_cast<size_t> (i)];
            }
            std::copy (inL.begin(), inL.end(), lastL.begin());
            std::copy (inR.begin(), inR.end(), lastR.begin());
            spectrum::fft (frame, fftSize);
            slot = (slot + partitions - 1) % partitions;
            std::copy (frame.begin(), frame.end(), history.begin() + static_cast<std::ptrdiff_t> (slot) * 2 * fftSize);

            accumulate (filter, sum);
            if (fading)
                accumulate (previous, sumPrevious);
            inverse (sum);
            if (fading)
                inverse (sumPrevious);
            // Overlap-save: the second half is valid.
            for (int i = 0; i < Block; ++i)
            {
                auto a = sum[static_cast<size_t> (2 * (Block + i))], b = sum[static_cast<size_t> (2 * (Block + i) + 1)];
                if (fading)
                {
                    const auto w = (static_cast<float> (i) + 0.5f) / Block;
                    a = a * w + sumPrevious[static_cast<size_t> (2 * (Block + i))] * (1.0f - w);
                    b = b * w + sumPrevious[static_cast<size_t> (2 * (Block + i) + 1)] * (1.0f - w);
                }
                outL[static_cast<size_t> (i)] = a;
                outR[static_cast<size_t> (i)] = b;
            }
            fading = false;
        }

        void accumulate (const std::vector<float>& h, std::vector<float>& out) noexcept
        {
            std::fill (out.begin(), out.end(), 0.0f);
            for (int p = 0; p < partitions; ++p)
            {
                const auto* x = history.data() + static_cast<size_t> ((slot + p) % partitions) * static_cast<size_t> (2 * fftSize);
                const auto* f = h.data() + static_cast<size_t> (p) * static_cast<size_t> (2 * fftSize);
                for (int k = 0; k < fftSize; ++k)
                {
                    const auto xr = x[2 * k], xi = x[2 * k + 1], fr = f[2 * k], fi = f[2 * k + 1];
                    out[static_cast<size_t> (2 * k)] += xr * fr - xi * fi;
                    out[static_cast<size_t> (2 * k + 1)] += xr * fi + xi * fr;
                }
            }
        }

        void inverse (std::vector<float>& x) noexcept
        {
            for (int k = 0; k < fftSize; ++k)
                x[static_cast<size_t> (2 * k + 1)] = -x[static_cast<size_t> (2 * k + 1)];
            spectrum::fft (x, fftSize);
            const auto scale = 1.0f / fftSize;
            for (int k = 0; k < fftSize; ++k)
            {
                x[static_cast<size_t> (2 * k)] *= scale;
                x[static_cast<size_t> (2 * k + 1)] *= -scale;
            }
        }

        std::vector<float> filter, previous, history, frame, sum, sumPrevious, design;
        std::vector<float> inL, inR, outL, outR, lastL, lastR;
        int pos = 0, slot = 0;
        bool fading = false, everDesigned = false;
    };
}
