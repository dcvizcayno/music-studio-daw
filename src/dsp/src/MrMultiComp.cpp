#include <ms/dsp/MrMultiComp.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <numbers>

namespace ms::dsp::mrMultiComp
{
    namespace
    {
        constexpr double butterworthQ = 0.7071067811865475244;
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

        inline void designAllPass2 (detail::Biquad& bq, double sr, double freq) noexcept
        {
            const double w = 2.0 * std::numbers::pi * freq / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) / (2.0 * butterworthQ);
            bq.set (1.0 - alpha, -2.0 * c, 1.0 + alpha, 1.0 + alpha, -2.0 * c, 1.0 - alpha);
        }

        struct LR4Channel
        {
            detail::Biquad lpLow1, lpLow2;
            detail::Biquad hpLow1, hpLow2;
            detail::Biquad lpHigh1, lpHigh2;
            detail::Biquad hpHigh1, hpHigh2;
            detail::Biquad apLowMatch;

            void design (double sr, double fLow, double fHigh) noexcept
            {
                lpLow1.lowPass (sr, fLow, butterworthQ);
                lpLow2.lowPass (sr, fLow, butterworthQ);
                hpLow1.highPass (sr, fLow, butterworthQ);
                hpLow2.highPass (sr, fLow, butterworthQ);

                lpHigh1.lowPass (sr, fHigh, butterworthQ);
                lpHigh2.lowPass (sr, fHigh, butterworthQ);
                hpHigh1.highPass (sr, fHigh, butterworthQ);
                hpHigh2.highPass (sr, fHigh, butterworthQ);

                designAllPass2 (apLowMatch, sr, fHigh);
            }

            void clear() noexcept
            {
                lpLow1.clear();  lpLow2.clear();
                hpLow1.clear();  hpLow2.clear();
                lpHigh1.clear(); lpHigh2.clear();
                hpHigh1.clear(); hpHigh2.clear();
                apLowMatch.clear();
            }

            void split (float x, float& low, float& mid, float& high) noexcept
            {
                const float lowRaw  = lpLow2.run (lpLow1.run (x));
                const float midHigh = hpLow2.run (hpLow1.run (x));
                low  = apLowMatch.run (lowRaw);
                mid  = lpHigh2.run (lpHigh1.run (midHigh));
                high = hpHigh2.run (hpHigh1.run (midHigh));
            }
        };

        struct BandState
        {
            detail::Glide threshGlide, makeupGlide, onGlide, muteGlide;
            float envDb = 0.0f;

            void prepare (double sr) noexcept
            {
                threshGlide.prepare (sr, 5.0f);
                makeupGlide.prepare (sr, 5.0f);
                onGlide.prepare (sr, 5.0f);
                muteGlide.prepare (sr, 5.0f);
                reset();
            }

            void reset() noexcept
            {
                threshGlide.reset();
                makeupGlide.reset();
                onGlide.reset();
                muteGlide.reset();
                envDb = 0.0f;
            }
        };

        class MrMultiCompEffect final : public Effect
        {
        public:
            MrMultiCompEffect() : Effect (EffectType::mrMultiComp) {}

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                for (auto& b : bands)
                    b.prepare (sampleRate);
                outputGlide.prepare (sampleRate, 5.0f);
                mixGlide.prepare (sampleRate, 5.0f);
                designedLowHz = -1.0;
                designedHighHz = -1.0;
                reset();
            }

            void reset() noexcept override
            {
                xoverL.clear();
                xoverR.clear();
                for (auto& b : bands)
                    b.reset();
                outputGlide.reset();
                mixGlide.reset();
                for (auto& g : bandGr)
                    g.store (0.0f, std::memory_order_relaxed);
                reduction.store (0.0f, std::memory_order_relaxed);
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                const double nyqCap = sampleRate * 0.45;
                double fLow  = std::clamp (static_cast<double> (param (xoverLowIndex)),  40.0,  std::min (1000.0, nyqCap * 0.5));
                double fHigh = std::clamp (static_cast<double> (param (xoverHighIndex)), 800.0, std::min (12000.0, nyqCap));
                if (fHigh < fLow * 1.5)
                {
                    fHigh = std::min (std::min (12000.0, nyqCap), fLow * 1.5);
                    fLow  = std::min (fLow, fHigh / 1.5);
                }

                if (std::fabs (fLow - designedLowHz) > 0.25 || std::fabs (fHigh - designedHighHz) > 0.5)
                {
                    xoverL.design (sampleRate, fLow, fHigh);
                    xoverR.design (sampleRate, fLow, fHigh);
                    designedLowHz = fLow;
                    designedHighHz = fHigh;
                }

                bool anySolo = false;
                for (int b = 0; b < numBands; ++b)
                    if (param (bandSoloIndex (b)) >= 0.5f)
                        anySolo = true;

                std::array<float, numBands> targetThresh {}, slopes {}, atkCoefs {}, relCoefs {}, targetMakeup {}, targetOn {}, targetMute {};
                for (int b = 0; b < numBands; ++b)
                {
                    targetThresh[static_cast<size_t> (b)] = std::clamp (param (bandThreshIndex (b)), -60.0f, 0.0f);
                    const float ratio = std::clamp (param (bandRatioIndex (b)), 1.0f, 20.0f);
                    slopes[static_cast<size_t> (b)]       = 1.0f - 1.0f / ratio;
                    atkCoefs[static_cast<size_t> (b)]     = timeCoef (std::clamp (param (bandAttackIndex (b)), 0.5f, 100.0f), sampleRate);
                    relCoefs[static_cast<size_t> (b)]     = timeCoef (std::clamp (param (bandReleaseIndex (b)), 10.0f, 1000.0f), sampleRate);
                    targetMakeup[static_cast<size_t> (b)] = dbToGain (std::clamp (param (bandMakeupIndex (b)), -12.0f, 18.0f));
                    targetOn[static_cast<size_t> (b)]     = param (bandOnIndex (b)) >= 0.5f ? 1.0f : 0.0f;
                    const bool soloed = param (bandSoloIndex (b)) >= 0.5f;
                    targetMute[static_cast<size_t> (b)]   = (! anySolo || soloed) ? 1.0f : 0.0f;
                }

                const float targetOut = dbToGain (std::clamp (param (outputIndex), -12.0f, 12.0f));
                const float targetMix = std::clamp (param (mixIndex), 0.0f, 1.0f);

                std::array<float, numBands> deepestBandGr { 0.0f, 0.0f, 0.0f };

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = std::isfinite (left[i]) ? left[i] : 0.0f;
                    const float inR = std::isfinite (right[i]) ? right[i] : 0.0f;

                    std::array<float, numBands> bL {}, bR {};
                    xoverL.split (inL, bL[0], bL[1], bL[2]);
                    xoverR.split (inR, bR[0], bR[1], bR[2]);

                    float sumL = 0.0f;
                    float sumR = 0.0f;

                    for (size_t b = 0; b < static_cast<size_t> (numBands); ++b)
                    {
                        auto& st = bands[b];
                        const float peak = std::max (std::fabs (bL[b]), std::fabs (bR[b]));
                        const float levelDb = gainToDb (peak);
                        const float thresh = st.threshGlide.next (targetThresh[b]);
                        const float makeup = st.makeupGlide.next (targetMakeup[b]);
                        const float onAmt  = st.onGlide.next (targetOn[b]);
                        const float muteG  = st.muteGlide.next (targetMute[b]);

                        const float over = levelDb - thresh;
                        float targetGrDb = 0.0f;
                        if (slopes[b] > 1.0e-5f)
                        {
                            if (over > 0.5f * kneeDb)
                                targetGrDb = -slopes[b] * over;
                            else if (over > -0.5f * kneeDb)
                            {
                                const float x = over + 0.5f * kneeDb;
                                targetGrDb = -slopes[b] * (x * x) / (2.0f * kneeDb);
                            }
                        }

                        const float c = targetGrDb < st.envDb ? atkCoefs[b] : relCoefs[b];
                        st.envDb += (targetGrDb - st.envDb) * c;
                        if (std::fabs (st.envDb) < 1.0e-5f)
                            st.envDb = 0.0f;

                        const float effectiveGr = st.envDb * onAmt;
                        if (effectiveGr < deepestBandGr[b])
                            deepestBandGr[b] = effectiveGr;

                        const float procGain = dbToGain (st.envDb) * makeup;
                        const float bandGain = (1.0f + (procGain - 1.0f) * onAmt) * muteG;
                        sumL += bL[b] * bandGain;
                        sumR += bR[b] * bandGain;
                    }

                    const float outG = outputGlide.next (targetOut);
                    const float mix  = mixGlide.next (targetMix);
                    if (mix <= 1.0e-6f)
                    {
                        left[i] = inL;
                        right[i] = inR;
                    }
                    else
                    {
                        const float wetL = sumL * outG;
                        const float wetR = sumR * outG;
                        left[i]  = inL + (wetL - inL) * mix;
                        right[i] = inR + (wetR - inR) * mix;
                    }
                }

                float worstGr = 0.0f;
                for (size_t b = 0; b < static_cast<size_t> (numBands); ++b)
                {
                    bandGr[b].store (deepestBandGr[b], std::memory_order_relaxed);
                    if (deepestBandGr[b] < worstGr)
                        worstGr = deepestBandGr[b];
                }
                reduction.store (worstGr, std::memory_order_relaxed);
            }

            [[nodiscard]] float currentBandGr (int band) const noexcept
            {
                return (band >= 0 && band < numBands)
                    ? bandGr[static_cast<size_t> (band)].load (std::memory_order_relaxed)
                    : 0.0f;
            }

        private:
            double sampleRate = 48000.0;
            double designedLowHz = -1.0;
            double designedHighHz = -1.0;
            LR4Channel xoverL, xoverR;
            std::array<BandState, numBands> bands {};
            detail::Glide outputGlide, mixGlide;
            std::array<std::atomic<float>, numBands> bandGr { 0.0f, 0.0f, 0.0f };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "xoverLow",   "Low Xover",   "Hz",  40.0f,  1000.0f,  120.0f, true,  false },
            ParamSpec { "xoverHigh",  "High Xover",  "Hz", 800.0f, 12000.0f, 2500.0f, true,  false },

            ParamSpec { "b1Thresh",   "Low Thresh",  "dB", -60.0f,     0.0f,  -20.0f, false, false },
            ParamSpec { "b1Ratio",    "Low Ratio",   ":1",   1.0f,    20.0f,    3.0f, true,  false },
            ParamSpec { "b1Attack",   "Low Attack",  "ms",   0.5f,   100.0f,   20.0f, true,  false },
            ParamSpec { "b1Release",  "Low Release", "ms",  10.0f,  1000.0f,  140.0f, true,  false },
            ParamSpec { "b1Makeup",   "Low Gain",    "dB", -12.0f,    18.0f,    0.0f, false, false },
            ParamSpec { "b1Solo",     "Low Solo",    "",     0.0f,     1.0f,    0.0f, false, true  },
            ParamSpec { "b1On",       "Low On",      "",     0.0f,     1.0f,    1.0f, false, true  },

            ParamSpec { "b2Thresh",   "Mid Thresh",  "dB", -60.0f,     0.0f,  -18.0f, false, false },
            ParamSpec { "b2Ratio",    "Mid Ratio",   ":1",   1.0f,    20.0f,    2.5f, true,  false },
            ParamSpec { "b2Attack",   "Mid Attack",  "ms",   0.5f,   100.0f,   12.0f, true,  false },
            ParamSpec { "b2Release",  "Mid Release", "ms",  10.0f,  1000.0f,  100.0f, true,  false },
            ParamSpec { "b2Makeup",   "Mid Gain",    "dB", -12.0f,    18.0f,    0.0f, false, false },
            ParamSpec { "b2Solo",     "Mid Solo",    "",     0.0f,     1.0f,    0.0f, false, true  },
            ParamSpec { "b2On",       "Mid On",      "",     0.0f,     1.0f,    1.0f, false, true  },

            ParamSpec { "b3Thresh",   "High Thresh", "dB", -60.0f,     0.0f,  -22.0f, false, false },
            ParamSpec { "b3Ratio",    "High Ratio",  ":1",   1.0f,    20.0f,    2.0f, true,  false },
            ParamSpec { "b3Attack",   "High Attack", "ms",   0.5f,   100.0f,    5.0f, true,  false },
            ParamSpec { "b3Release",  "High Release","ms",  10.0f,  1000.0f,   80.0f, true,  false },
            ParamSpec { "b3Makeup",   "High Gain",   "dB", -12.0f,    18.0f,    0.0f, false, false },
            ParamSpec { "b3Solo",     "High Solo",   "",     0.0f,     1.0f,    0.0f, false, true  },
            ParamSpec { "b3On",       "High On",     "",     0.0f,     1.0f,    1.0f, false, true  },

            ParamSpec { "output",     "Output",      "dB", -12.0f,    12.0f,    0.0f, false, false },
            ParamSpec { "mix",        "Mix",         "%",    0.0f,     1.0f,    1.0f, false, false }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrMultiCompEffect>();
    }

    float bandGainReductionDb (const Effect& fx, int band) noexcept
    {
        const auto* mc = dynamic_cast<const MrMultiCompEffect*> (&fx);
        return mc != nullptr ? mc->currentBandGr (band) : 0.0f;
    }
}
