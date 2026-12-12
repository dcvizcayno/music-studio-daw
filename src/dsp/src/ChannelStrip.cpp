#include <ms/dsp/ChannelStrip.h>

#include "Biquad.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <utility>

namespace ms::dsp
{
    namespace
    {
        constexpr double maxFreqOfNyquist = 0.45;   // keep every band below Nyquist at any sample rate

        void design (std::array<detail::Biquad, 3>& f, const ChannelEqSettings& s, double sr) noexcept
        {
            const auto top = sr * maxFreqOfNyquist;
            f[0].lowShelf (sr, std::clamp<double> (s.lowFreq, 10.0, top), s.lowGain);
            f[1].peak (sr, std::clamp<double> (s.midFreq, 10.0, top), std::clamp<double> (s.midWidth, 0.1, 20.0), s.midGain);
            f[2].highShelf (sr, std::clamp<double> (s.highFreq, 10.0, top), s.highGain);
        }
    }

    struct ChannelEq::State
    {
        double sampleRate = 48000.0;
        ChannelEqSettings settings;
        bool designed = false;
        std::array<std::array<detail::Biquad, 3>, 2> bands {};   // [side][band]
    };

    ChannelEq::ChannelEq() : state (new State()) {}
    ChannelEq::~ChannelEq() { delete state; }
    ChannelEq::ChannelEq (ChannelEq&& o) noexcept : state (std::exchange (o.state, nullptr)) {}
    ChannelEq& ChannelEq::operator= (ChannelEq&& o) noexcept
    {
        if (this != &o)
        {
            delete state;
            state = std::exchange (o.state, nullptr);
        }
        return *this;
    }

    void ChannelEq::prepare (double sampleRate) noexcept
    {
        if (state == nullptr)
            return;
        state->sampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
        state->designed = false;
        reset();
    }

    void ChannelEq::reset() noexcept
    {
        if (state == nullptr)
            return;
        for (auto& side : state->bands)
            for (auto& b : side)
                b.clear();
    }

    void ChannelEq::set (const ChannelEqSettings& s) noexcept
    {
        if (state == nullptr || (state->designed && s == state->settings))
            return;
        if (! state->settings.active() && s.active())
            reset();   // starting from rest: no stale state from the last time it ran
        state->settings = s;
        for (auto& side : state->bands)
            design (side, s, state->sampleRate);
        state->designed = true;
    }

    void ChannelEq::process (float* left, float* right, int numSamples) noexcept
    {
        if (state == nullptr || ! state->designed || ! state->settings.active())
            return;
        float* io[2] = { left, right };
        for (size_t c = 0; c < 2; ++c)
        {
            auto& f = state->bands[c];
            auto* x = io[c];
            for (int i = 0; i < numSamples; ++i)
                x[i] = f[2].run (f[1].run (f[0].run (x[i])));
        }
    }

    double ChannelEq::responseDb (const ChannelEqSettings& s, double sampleRate, double frequency) noexcept
    {
        if (! s.active())
            return 0.0;
        std::array<detail::Biquad, 3> f {};
        design (f, s, sampleRate);
        const auto w = 2.0 * std::numbers::pi * std::clamp (frequency, 1.0, sampleRate * 0.5) / sampleRate;
        const std::complex<double> z1 = std::polar (1.0, -w), z2 = z1 * z1;
        std::complex<double> h { 1.0, 0.0 };
        for (const auto& b : f)
            h *= (b.b0 + b.b1 * z1 + b.b2 * z2) / (1.0 + b.a1 * z1 + b.a2 * z2);
        return 20.0 * std::log10 (std::max (std::abs (h), 1.0e-9));
    }

    void applyStereoTools (float* left, float* right, int numSamples, bool invertPolarity, float separation, bool swapSides) noexcept
    {
        if (invertPolarity)
            for (int i = 0; i < numSamples; ++i)
            {
                left[i] = -left[i];
                right[i] = -right[i];
            }

        if (separation != 0.0f)
        {
            // Mid/side: +1 removes the side (mono), -1 doubles it (wider). Mid is never touched.
            const auto sep = std::clamp (separation, -1.0f, 1.0f);
            const auto sideGain = 1.0f - sep;   // 0 at +1 (mono), 1 at 0, 2 at -1 (wider)
            for (int i = 0; i < numSamples; ++i)
            {
                const auto mid = 0.5f * (left[i] + right[i]);
                const auto side = 0.5f * (left[i] - right[i]) * sideGain;
                left[i] = mid + side;
                right[i] = mid - side;
            }
        }

        if (swapSides)
            for (int i = 0; i < numSamples; ++i)
                std::swap (left[i], right[i]);
    }

    void StereoDelay::allocate (int maxDelaySamples)
    {
        size = std::max (1, maxDelaySamples + 1);
        bufL.assign (static_cast<size_t> (size), 0.0f);
        bufR.assign (static_cast<size_t> (size), 0.0f);
        write = 0;
        lastDelay = 0;
    }

    void StereoDelay::clear() noexcept
    {
        std::fill (bufL.begin(), bufL.end(), 0.0f);
        std::fill (bufR.begin(), bufR.end(), 0.0f);
        write = 0;
        lastDelay = 0;
    }

    void StereoDelay::process (float* left, float* right, int numSamples, int delay) noexcept
    {
        delay = std::clamp (delay, 0, capacity());
        if (delay == 0 || size <= 1)
        {
            lastDelay = 0;
            return;
        }
        if (lastDelay == 0)
            clear();   // starting again: nothing old comes out
        lastDelay = delay;
        for (int i = 0; i < numSamples; ++i)
        {
            bufL[static_cast<size_t> (write)] = left[i];
            bufR[static_cast<size_t> (write)] = right[i];
            auto read = write - delay;
            if (read < 0) read += size;
            left[i] = bufL[static_cast<size_t> (read)];
            right[i] = bufR[static_cast<size_t> (read)];
            if (++write >= size) write = 0;
        }
    }
}
