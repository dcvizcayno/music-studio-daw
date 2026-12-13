#pragma once

#include <algorithm>
#include <cmath>

namespace ms::dsp::detail
{
    /** A one-pole glide toward a moving target, for gain and mix controls, so automation and knob
        moves change the sound smoothly instead of in a step every block (audit L4, ADR-0117).
        Audio thread only. The first value after prepare or reset is taken as it is. */
    struct Glide
    {
        float value = 0.0f;
        float coef = 1.0f;      // 1 = jump straight to the target (before prepare)
        bool primed = false;

        void prepare (double sampleRate, float timeMs = 10.0f) noexcept
        {
            const auto samples = std::max (1.0f, timeMs * 0.001f * static_cast<float> (sampleRate));
            coef = 1.0f - std::exp (-1.0f / samples);
            primed = false;
        }

        void reset() noexcept { primed = false; }

        float next (float target) noexcept
        {
            if (! primed)
            {
                value = target;
                primed = true;
                return value;
            }
            value += (target - value) * coef;
            if (std::fabs (target - value) <= 1.0e-6f * std::max (1.0f, std::fabs (target)))
                value = target;   // settle exactly, so a still control costs nothing and never drifts
            return value;
        }
    };
}
