#include <ms/dsp/OutputGuard.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ms::dsp
{
    namespace
    {
        /** NaN or infinity, tested on the bits so no compiler flag can optimise it away. */
        bool notFinite (float x) noexcept
        {
            std::uint32_t bits = 0;
            std::memcpy (&bits, &x, sizeof bits);
            return (bits & 0x7f800000u) == 0x7f800000u;
        }
    }

    void OutputGuard::prepare (double sampleRate) noexcept
    {
        const auto sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        fadeOutStep = 1.0f / static_cast<float> (std::max (1.0, sr * fadeOutSeconds));
        fadeInStep = 1.0f / static_cast<float> (std::max (1.0, sr * fadeInSeconds));
        holdSamples = static_cast<std::int64_t> (sr * holdSeconds);
    }

    void OutputGuard::process (float* const* channels, int numChannels, int numSamples) noexcept
    {
        if (channels == nullptr || numChannels <= 0 || numSamples <= 0)
            return;

        // 1. Find bad samples, silence non-finite ones and hold everything at the ceiling.
        bool bad = false, clipped = false;
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* x = channels[ch];
            if (x == nullptr)
                continue;
            for (int i = 0; i < numSamples; ++i)
            {
                const auto v = x[i];
                if (notFinite (v))
                {
                    x[i] = 0.0f;
                    bad = true;
                }
                else if (v > ceiling || v < -ceiling)
                {
                    clipped = true;
                    bad = bad || std::abs (v) > runawayLevel;
                    x[i] = v > 0.0f ? ceiling : -ceiling;
                }
            }
        }

        if (clipped)
            clipCount.fetch_add (1, std::memory_order_relaxed);

        // 2. Trip, or count down the hold once the signal is sane again.
        if (bad)
        {
            if (! tripped)
                tripCount.fetch_add (1, std::memory_order_relaxed);
            tripped = true;
            holdLeft = holdSamples;
        }
        else if (tripped)
        {
            holdLeft -= numSamples;
            if (holdLeft <= 0)
                tripped = false;   // fades back in from the next block
        }

        // 3. Gain: unity and not tripped is the common case and touches nothing.
        if (! tripped && gain >= 1.0f)
        {
            muted.store (false, std::memory_order_relaxed);
            return;
        }

        const auto start = gain;
        auto end = start;
        bool any = false;
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto* x = channels[ch];
            if (x == nullptr)
                continue;
            auto g = start;
            for (int i = 0; i < numSamples; ++i)
            {
                g = tripped ? std::max (0.0f, g - fadeOutStep) : std::min (1.0f, g + fadeInStep);
                x[i] *= g;
            }
            end = g;
            any = true;
        }
        if (! any)   // every channel was null: still move the ramp on
        {
            const auto steps = static_cast<float> (numSamples);
            end = tripped ? std::max (0.0f, start - fadeOutStep * steps) : std::min (1.0f, start + fadeInStep * steps);
        }
        gain = end;
        muted.store (tripped || gain < 1.0f, std::memory_order_relaxed);
    }
}
