#include <ms/dsp/MrToneShaper.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::dsp::mrToneShaper
{
    namespace
    {
        constexpr double kPassiveAtten = 0.1;   // Nominal -20 dB passive insertion loss
        constexpr double kPassiveRecov = 10.0;  // Exact +20 dB clean linear line-amp recovery

        [[nodiscard]] float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f;
        }

        [[nodiscard]] float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db / 20.0f);
        }

        class MrToneShaper final : public Effect
        {
        public:
            MrToneShaper() : Effect (EffectType::mrToneShaper) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                toneGlide.prepare (sampleRate, 6.0f);
                bodyGlide.prepare (sampleRate, 6.0f);
                outGlide.prepare (sampleRate, 5.0f);
                cachedTone = -1.0e6f;
                cachedBody = -1.0e6f;
                reset();
            }

            void reset() noexcept override
            {
                for (auto& b : toneShelf) b.clear();
                for (auto& b : bodyBell) b.clear();
                for (auto& b : bodyShelf) b.clear();
                toneGlide.reset();
                bodyGlide.reset();
                outGlide.reset();
                cachedTone = -1.0e6f;
                cachedBody = -1.0e6f;
            }

            void process (float* left, float* right, int n, const float*, const float*, double) noexcept override
            {
                if (n <= 0 || left == nullptr || right == nullptr)
                    return;

                const float toneTarget = std::clamp (param (toneIndex), -10.0f, 10.0f);
                const float bodyTarget = std::clamp (param (bodyIndex), -10.0f, 10.0f);
                const float outDb      = std::clamp (param (outputIndex), -18.0f, 18.0f);
                const float outTarget  = std::fabs (outDb) <= 1.0e-5f ? 1.0f : dbToGain (outDb);

                for (int i = 0; i < n; ++i)
                {
                    const float inL = sanitize (left[i]);
                    const float inR = sanitize (right[i]);

                    const float tone = toneGlide.next (toneTarget);
                    const float body = bodyGlide.next (bodyTarget);
                    const float outGain = outGlide.next (outTarget);

                    // Update filter coefficients whenever gliding (every 8 samples) or on target arrival
                    if ((i & 7) == 0 || (std::fabs (tone - cachedTone) > 1.0e-4f || std::fabs (body - cachedBody) > 1.0e-4f))
                        updateFilters (tone, body);

                    const bool isNeutralEq = std::fabs (tone) <= 1.0e-5f && std::fabs (body) <= 1.0e-5f;
                    if (isNeutralEq && std::fabs (outGain - 1.0f) <= 1.0e-6f && std::fabs (outTarget - 1.0f) <= 1.0e-6f)
                    {
                        // Bit-transparent exact unity passthrough when Tone=0, Body=0, Output=0 dB
                        left[i] = inL;
                        right[i] = inR;
                        continue;
                    }

                    // Passive linear network: nominal -20 dB attenuation -> passive Tone & Body stages -> exact +20 dB linear recovery
                    float sL = static_cast<float> (static_cast<double> (inL) * kPassiveAtten);
                    float sR = static_cast<float> (static_cast<double> (inR) * kPassiveAtten);

                    if (std::fabs (tone) > 1.0e-5f)
                    {
                        sL = toneShelf[0].run (sL);
                        sR = toneShelf[1].run (sR);
                    }
                    if (std::fabs (body) > 1.0e-5f)
                    {
                        sL = bodyShelf[0].run (bodyBell[0].run (sL));
                        sR = bodyShelf[1].run (bodyBell[1].run (sR));
                    }

                    sL = static_cast<float> (static_cast<double> (sL) * kPassiveRecov) * outGain;
                    sR = static_cast<float> (static_cast<double> (sR) * kPassiveRecov) * outGain;

                    left[i] = sanitize (sL);
                    right[i] = sanitize (sR);
                }
            }

        private:
            void updateFilters (float tone, float body) noexcept
            {
                if (std::fabs (tone - cachedTone) <= 1.0e-5f && std::fabs (body - cachedBody) <= 1.0e-5f)
                    return;
                cachedTone = tone;
                cachedBody = body;

                const double nyqSafe = sampleRate * 0.45;

                // Asymmetric passive high shelf:
                // - Boost centers smoothly higher (~2.4 kHz) for airy sheen without upper-mid harshness (+12 dB max)
                // - Cut hinges slightly lower (~1.5 kHz) for natural warm darkening (-12 dB max)
                const double toneDb = static_cast<double> (tone) * 1.2;
                const double toneHz = tone >= 0.0f ? 2400.0 : 1500.0;

                // Passive Body contour:
                // - Boost adds warm chest weight (broad bell @ 180 Hz + gentle low shelf @ 110 Hz, ~+10 dB total)
                // - Cut gently cleans mud/boxiness (broad bell @ 240 Hz + subtle shelf @ 140 Hz, ~-10 dB total)
                const double bodyBellDb = static_cast<double> (body) * 0.65;
                const double bodyShelfDb = static_cast<double> (body) * 0.35;
                const double bodyBellHz = body >= 0.0f ? 185.0 : 240.0;
                const double bodyShelfHz = body >= 0.0f ? 110.0 : 140.0;

                for (size_t c = 0; c < 2; ++c)
                {
                    toneShelf[c].highShelf (sampleRate, std::min (toneHz, nyqSafe), toneDb);
                    bodyBell[c].peak       (sampleRate, std::min (bodyBellHz, nyqSafe), 0.65, bodyBellDb);
                    bodyShelf[c].lowShelf  (sampleRate, std::min (bodyShelfHz, nyqSafe), bodyShelfDb);
                }
            }

            double sampleRate = 48000.0;
            float cachedTone = -1.0e6f;
            float cachedBody = -1.0e6f;

            std::array<detail::Biquad, 2> toneShelf {};
            std::array<detail::Biquad, 2> bodyBell {};
            std::array<detail::Biquad, 2> bodyShelf {};

            detail::Glide toneGlide {};
            detail::Glide bodyGlide {};
            detail::Glide outGlide {};
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "tone",     "Tone",   "",   -10.0f, 10.0f, 0.0f },
            ParamSpec { "body",     "Body",   "",   -10.0f, 10.0f, 0.0f },
            ParamSpec { "outputDb", "Output", "dB", -18.0f, 18.0f, 0.0f }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrToneShaper>();
    }
}
