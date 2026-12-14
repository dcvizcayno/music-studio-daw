#include <ms/dsp/MrUtility.h>

#include "Glide.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace ms::dsp::mrUtility
{
    namespace
    {
        constexpr float silenceEnergyFloor = 1.0e-6f;   // -60 dBFS RMS^2

        [[nodiscard]] inline float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        class MrUtilityEffect final : public Effect
        {
        public:
            MrUtilityEffect() : Effect (EffectType::mrUtility) {}

            void prepare (double sr, int) override
            {
                const double validSr = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                sampleRate = validSr;
                constexpr float smoothMs = 5.0f;
                trimGlide.prepare (validSr, smoothMs);
                sideGlide.prepare (validSr, smoothMs);
                balLGlide.prepare (validSr, smoothMs);
                balRGlide.prepare (validSr, smoothMs);
                polLGlide.prepare (validSr, smoothMs);
                polRGlide.prepare (validSr, smoothMs);
                swapGlide.prepare (validSr, smoothMs);
                // ~150 ms exponential window for steady phase correlation metering
                const double corrSamples = std::max (1.0, 0.150 * validSr);
                corrAlpha = static_cast<float> (1.0 - std::exp (-1.0 / corrSamples));
                reset();
            }

            void reset() noexcept override
            {
                trimGlide.reset();
                sideGlide.reset();
                balLGlide.reset();
                balRGlide.reset();
                polLGlide.reset();
                polRGlide.reset();
                swapGlide.reset();
                emaLR = 0.0f;
                emaLL = 0.0f;
                emaRR = 0.0f;
                corrAtomic.store (0.0f, std::memory_order_relaxed);
                signalAtomic.store (false, std::memory_order_relaxed);
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                const float targetTrim = dbToGain (param (gainDbIndex));
                const bool monoOn = param (monoIndex) >= 0.5f;
                const float targetSide = monoOn ? 0.0f : std::clamp (param (widthIndex), 0.0f, 2.0f);
                const float bal = std::clamp (param (balanceIndex), -1.0f, 1.0f);
                const float targetBalL = bal > 0.0f ? (1.0f - bal) : 1.0f;
                const float targetBalR = bal < 0.0f ? (1.0f + bal) : 1.0f;
                const float targetPolL = param (invertLIndex) >= 0.5f ? -1.0f : 1.0f;
                const float targetPolR = param (invertRIndex) >= 0.5f ? -1.0f : 1.0f;
                const float targetSwap = param (swapLRIndex) >= 0.5f ? 1.0f : 0.0f;

                // Prime glides immediately on the first block after prepare/reset.
                const bool neutralTargets = (std::fabs (targetTrim - 1.0f) <= 1.0e-6f)
                                         && (std::fabs (targetSide - 1.0f) <= 1.0e-6f)
                                         && (std::fabs (targetBalL - 1.0f) <= 1.0e-6f)
                                         && (std::fabs (targetBalR - 1.0f) <= 1.0e-6f)
                                         && (targetPolL > 0.5f)
                                         && (targetPolR > 0.5f)
                                         && (targetSwap < 0.5f);

                const bool settledNeutral = neutralTargets
                    && (! trimGlide.primed || std::fabs (trimGlide.value - 1.0f) <= 1.0e-6f)
                    && (! sideGlide.primed || std::fabs (sideGlide.value - 1.0f) <= 1.0e-6f)
                    && (! balLGlide.primed || std::fabs (balLGlide.value - 1.0f) <= 1.0e-6f)
                    && (! balRGlide.primed || std::fabs (balRGlide.value - 1.0f) <= 1.0e-6f)
                    && (! polLGlide.primed || std::fabs (polLGlide.value - 1.0f) <= 1.0e-6f)
                    && (! polRGlide.primed || std::fabs (polRGlide.value - 1.0f) <= 1.0e-6f)
                    && (! swapGlide.primed || std::fabs (swapGlide.value) <= 1.0e-6f);

                if (settledNeutral)
                {
                    // Ensure glides are primed to exact neutral so a future change ramps cleanly.
                    (void) trimGlide.next (1.0f);
                    (void) sideGlide.next (1.0f);
                    (void) balLGlide.next (1.0f);
                    (void) balRGlide.next (1.0f);
                    (void) polLGlide.next (1.0f);
                    (void) polRGlide.next (1.0f);
                    (void) swapGlide.next (0.0f);

                    for (int i = 0; i < numSamples; ++i)
                    {
                        float l = left[i];
                        float r = right[i];
                        if (! std::isfinite (l)) { l = 0.0f; left[i] = 0.0f; }
                        if (! std::isfinite (r)) { r = 0.0f; right[i] = 0.0f; }
                        updateCorrelation (l, r);
                    }
                    publishCorrelation();
                    return;   // exact bit-transparent passthrough for all finite audio
                }

                for (int i = 0; i < numSamples; ++i)
                {
                    float l = std::isfinite (left[i]) ? left[i] : 0.0f;
                    float r = std::isfinite (right[i]) ? right[i] : 0.0f;

                    const float trim = trimGlide.next (targetTrim);
                    const float sideG = sideGlide.next (targetSide);
                    const float balL = balLGlide.next (targetBalL);
                    const float balR = balRGlide.next (targetBalR);
                    const float polL = polLGlide.next (targetPolL);
                    const float polR = polRGlide.next (targetPolR);
                    const float sw = swapGlide.next (targetSwap);

                    // 1. Calibrated trim + independent L/R polarity
                    l *= trim * polL;
                    r *= trim * polR;

                    // 2. Click-free L/R channel swap
                    if (sw > 0.0f)
                    {
                        const float nl = l + (r - l) * sw;
                        const float nr = r + (l - r) * sw;
                        l = nl;
                        r = nr;
                    }

                    // 3. Stereo width / mono collapse via Mid/Side (identical math to applyStereoTools)
                    if (std::fabs (sideG - 1.0f) > 1.0e-6f)
                    {
                        const float mid = 0.5f * (l + r);
                        const float side = 0.5f * (l - r) * sideG;
                        l = mid + side;
                        r = mid - side;
                    }

                    // 4. Stereo balance (attenuate opposite side, unity at center)
                    l *= balL;
                    r *= balR;

                    left[i] = l;
                    right[i] = r;
                    updateCorrelation (l, r);
                }
                publishCorrelation();
            }

            [[nodiscard]] float currentCorrelation() const noexcept
            {
                return corrAtomic.load (std::memory_order_relaxed);
            }

            [[nodiscard]] bool currentHasSignal() const noexcept
            {
                return signalAtomic.load (std::memory_order_relaxed);
            }

        private:
            inline void updateCorrelation (float l, float r) noexcept
            {
                emaLR += corrAlpha * (l * r - emaLR);
                emaLL += corrAlpha * (l * l - emaLL);
                emaRR += corrAlpha * (r * r - emaRR);
                // Flush subnormal tails
                if (std::fabs (emaLR) < 1.0e-20f) emaLR = 0.0f;
                if (emaLL < 1.0e-20f) emaLL = 0.0f;
                if (emaRR < 1.0e-20f) emaRR = 0.0f;
            }

            inline void publishCorrelation() noexcept
            {
                const float totalEnergy = 0.5f * (emaLL + emaRR);
                const bool active = totalEnergy >= silenceEnergyFloor;
                signalAtomic.store (active, std::memory_order_relaxed);
                if (! active)
                {
                    corrAtomic.store (0.0f, std::memory_order_relaxed);
                    return;
                }
                const float denom = std::sqrt (emaLL * emaRR);
                const float c = denom > 1.0e-12f ? std::clamp (emaLR / denom, -1.0f, 1.0f) : 0.0f;
                corrAtomic.store (c, std::memory_order_relaxed);
            }

            double sampleRate = 48000.0;
            detail::Glide trimGlide, sideGlide, balLGlide, balRGlide, polLGlide, polRGlide, swapGlide;
            float corrAlpha = 1.0f / 7200.0f;
            float emaLR = 0.0f;
            float emaLL = 0.0f;
            float emaRR = 0.0f;
            std::atomic<float> corrAtomic { 0.0f };
            std::atomic<bool> signalAtomic { false };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "gainDb",  "Trim",     "dB", -36.0f, 36.0f, 0.0f, false, false },
            ParamSpec { "width",   "Width",    "%",   0.0f,   2.0f, 1.0f, false, false },
            ParamSpec { "balance", "Balance",  "%",  -1.0f,   1.0f, 0.0f, false, false },
            ParamSpec { "invertL", "Invert L", "",    0.0f,   1.0f, 0.0f, false, true  },
            ParamSpec { "invertR", "Invert R", "",    0.0f,   1.0f, 0.0f, false, true  },
            ParamSpec { "mono",    "Mono",     "",    0.0f,   1.0f, 0.0f, false, true  },
            ParamSpec { "swapLR",  "Swap L/R", "",    0.0f,   1.0f, 0.0f, false, true  }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrUtilityEffect>();
    }

    float correlation (const Effect& fx) noexcept
    {
        const auto* u = dynamic_cast<const MrUtilityEffect*> (&fx);
        return u != nullptr ? u->currentCorrelation() : 0.0f;
    }

    bool hasSignal (const Effect& fx) noexcept
    {
        const auto* u = dynamic_cast<const MrUtilityEffect*> (&fx);
        return u != nullptr ? u->currentHasSignal() : false;
    }
}
