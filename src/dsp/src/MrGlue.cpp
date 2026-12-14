#include <ms/dsp/MrGlue.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::dsp::mrGlue
{
    namespace
    {
        constexpr std::array<float, 3> ratioTable   { 2.0f, 4.0f, 10.0f };
        constexpr std::array<float, 6> attackMsTbl  { 0.1f, 0.3f, 1.0f, 3.0f, 10.0f, 30.0f };
        constexpr std::array<float, 4> releaseMsTbl { 100.0f, 300.0f, 600.0f, 1200.0f };
        constexpr float kneeDb = 4.0f;

        [[nodiscard]] inline float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] inline float gainToDb (float g) noexcept
        {
            return g > 1.0e-6f ? 20.0f * std::log10 (g) : -120.0f;
        }

        [[nodiscard]] inline float timeCoef (float timeMs, double sr) noexcept
        {
            const double samples = std::max (1.0, static_cast<double> (timeMs) * 0.001 * sr);
            return static_cast<float> (1.0 - std::exp (-1.0 / samples));
        }

        class MrGlueEffect final : public Effect
        {
        public:
            MrGlueEffect() : Effect (EffectType::mrGlue) {}

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                threshGlide.prepare (sampleRate, 5.0f);
                makeupGlide.prepare (sampleRate, 5.0f);
                mixGlide.prepare (sampleRate, 5.0f);
                autoFastRelCoef = timeCoef (75.0f, sampleRate);
                autoSlowAtkCoef = timeCoef (90.0f, sampleRate);
                autoSlowRelCoef = timeCoef (750.0f, sampleRate);
                designedHpfHz = -1.0f;
                reset();
            }

            void reset() noexcept override
            {
                threshGlide.reset();
                makeupGlide.reset();
                mixGlide.reset();
                scHpfL.clear();
                scHpfR.clear();
                envDb = 0.0f;
                autoFastDb = 0.0f;
                autoSlowDb = 0.0f;
                reduction.store (0.0f, std::memory_order_relaxed);
            }

            void process (float* left, float* right, int numSamples,
                          const float* sidechainL, const float* sidechainR, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                const float targetThresh = std::clamp (param (thresholdIndex), -40.0f, 0.0f);
                const int ratioIdx = std::clamp (static_cast<int> (std::lround (param (ratioIndex))), 0, 2);
                const int atkIdx   = std::clamp (static_cast<int> (std::lround (param (attackIndex))), 0, 5);
                const int relIdx   = std::clamp (static_cast<int> (std::lround (param (releaseIndex))), 0, 4);
                const float hpfHz  = std::clamp (param (scHpfIndex), 20.0f, 250.0f);
                const float targetMakeup = dbToGain (std::clamp (param (makeupIndex), 0.0f, 20.0f));
                const float targetMix = std::clamp (param (mixIndex), 0.0f, 1.0f);

                const float ratio = ratioTable[static_cast<size_t> (ratioIdx)];
                const float slope = 1.0f - 1.0f / ratio;
                const float atkCoef = timeCoef (attackMsTbl[static_cast<size_t> (atkIdx)], sampleRate);
                const bool autoRel = (relIdx >= 4);
                const float fixedRelCoef = autoRel ? autoFastRelCoef : timeCoef (releaseMsTbl[static_cast<size_t> (relIdx)], sampleRate);

                const bool hpfOn = hpfHz > 20.5f;
                if (hpfOn && std::fabs (hpfHz - designedHpfHz) > 0.25f)
                {
                    const double clampedHz = std::clamp (static_cast<double> (hpfHz), 20.0, sampleRate * 0.45);
                    scHpfL.highPass (sampleRate, clampedHz, 0.7071067811865476);
                    scHpfR.highPass (sampleRate, clampedHz, 0.7071067811865476);
                    designedHpfHz = hpfHz;
                }
                else if (! hpfOn && designedHpfHz > 0.0f)
                {
                    scHpfL.clear();
                    scHpfR.clear();
                    designedHpfHz = -1.0f;
                }

                const bool extKey = (sidechainL != nullptr && sidechainR != nullptr);
                float deepestGrDb = 0.0f;

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = std::isfinite (left[i]) ? left[i] : 0.0f;
                    const float inR = std::isfinite (right[i]) ? right[i] : 0.0f;
                    float kL = extKey ? (std::isfinite (sidechainL[i]) ? sidechainL[i] : 0.0f) : inL;
                    float kR = extKey ? (std::isfinite (sidechainR[i]) ? sidechainR[i] : 0.0f) : inR;

                    if (hpfOn)
                    {
                        kL = scHpfL.run (kL);
                        kR = scHpfR.run (kR);
                    }

                    // Stereo-linked detector: identical GR scalar applied to L and R
                    const float peak = std::max (std::fabs (kL), std::fabs (kR));
                    const float levelDb = gainToDb (peak);
                    const float thresh = threshGlide.next (targetThresh);
                    const float makeup = makeupGlide.next (targetMakeup);
                    const float mix = mixGlide.next (targetMix);

                    const float over = levelDb - thresh;
                    float targetGrDb = 0.0f;
                    if (over > 0.5f * kneeDb)
                        targetGrDb = -slope * over;
                    else if (over > -0.5f * kneeDb)
                    {
                        const float x = over + 0.5f * kneeDb;
                        targetGrDb = -slope * (x * x) / (2.0f * kneeDb);
                    }

                    if (autoRel)
                    {
                        // Dual-stage program-dependent release (fast transient stage + slow sustained stage)
                        const float cFast = targetGrDb < autoFastDb ? atkCoef : autoFastRelCoef;
                        autoFastDb += (targetGrDb - autoFastDb) * cFast;
                        const float cSlow = targetGrDb < autoSlowDb ? autoSlowAtkCoef : autoSlowRelCoef;
                        autoSlowDb += (targetGrDb - autoSlowDb) * cSlow;
                        envDb = std::min (autoFastDb, autoSlowDb);
                    }
                    else
                    {
                        const float c = targetGrDb < envDb ? atkCoef : fixedRelCoef;
                        envDb += (targetGrDb - envDb) * c;
                        autoFastDb = envDb;
                        autoSlowDb = envDb;
                    }

                    if (std::fabs (envDb) < 1.0e-5f) envDb = 0.0f;
                    if (std::fabs (autoFastDb) < 1.0e-5f) autoFastDb = 0.0f;
                    if (std::fabs (autoSlowDb) < 1.0e-5f) autoSlowDb = 0.0f;

                    if (envDb < deepestGrDb)
                        deepestGrDb = envDb;

                    if (mix <= 1.0e-6f)
                    {
                        left[i] = inL;
                        right[i] = inR;
                    }
                    else
                    {
                        const float compGain = dbToGain (envDb) * makeup;
                        const float wetL = inL * compGain;
                        const float wetR = inR * compGain;
                        left[i] = inL + (wetL - inL) * mix;
                        right[i] = inR + (wetR - inR) * mix;
                    }
                }

                reduction.store (deepestGrDb, std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0;
            detail::Glide threshGlide, makeupGlide, mixGlide;
            detail::Biquad scHpfL, scHpfR;
            float designedHpfHz = -1.0f;
            float autoFastRelCoef = 0.001f;
            float autoSlowAtkCoef = 0.001f;
            float autoSlowRelCoef = 0.0001f;
            float envDb = 0.0f;
            float autoFastDb = 0.0f;
            float autoSlowDb = 0.0f;
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "threshold", "Threshold", "dB", -40.0f,  0.0f, -12.0f, false, false, nullptr },
            ParamSpec { "ratio",     "Ratio",     "",     0.0f,  2.0f,   1.0f, false, false, "2:1|4:1|10:1" },
            ParamSpec { "attack",    "Attack",    "",     0.0f,  5.0f,   4.0f, false, false, "0.1 ms|0.3 ms|1 ms|3 ms|10 ms|30 ms" },
            ParamSpec { "release",   "Release",   "",     0.0f,  4.0f,   4.0f, false, false, "0.1 s|0.3 s|0.6 s|1.2 s|Auto" },
            ParamSpec { "scHpf",     "SC HPF",    "Hz",  20.0f, 250.0f, 60.0f, true,  false, nullptr },
            ParamSpec { "makeup",    "Makeup",    "dB",   0.0f,  20.0f,  0.0f, false, false, nullptr },
            ParamSpec { "mix",       "Mix",       "%",    0.0f,   1.0f,  1.0f, false, false, nullptr }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrGlueEffect>();
    }
}
