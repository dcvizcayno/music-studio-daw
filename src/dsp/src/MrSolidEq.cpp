#include <ms/dsp/MrSolidEq.h>

#include "Biquad.h"
#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::dsp::mrSolidEq
{
    namespace
    {
        constexpr double kTwoPi = 6.28318530717958647692;

        [[nodiscard]] float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f;
        }

        [[nodiscard]] float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db / 20.0f);
        }

        /** One-pole 6 dB/oct high-pass used with a 12 dB/oct biquad to form an 18 dB/oct console HPF. */
        struct OnePoleHpf
        {
            void setCutoff (double sr, double fc) noexcept
            {
                const double w = std::tan (std::clamp (fc / std::max (8000.0, sr), 1.0e-5, 0.45) * 3.14159265358979323846);
                a = static_cast<float> ((1.0 - w) / (1.0 + w));
                g = static_cast<float> (1.0 / (1.0 + w));
            }

            void clear() noexcept { x1 = 0.0f; y1 = 0.0f; }

            float run (float x) noexcept
            {
                const float y = g * (x - x1) + a * y1;
                x1 = x;
                y1 = std::isfinite (y) ? y : 0.0f;
                return y1;
            }

            float a = 0.99f, g = 0.995f, x1 = 0.0f, y1 = 0.0f;
        };

        struct DcBlocker
        {
            void prepare (double sr) noexcept
            {
                r = static_cast<float> (std::clamp (1.0 - (kTwoPi * 15.0 / std::max (8000.0, sr)), 0.90, 0.9998));
                reset();
            }

            void reset() noexcept { x1 = 0.0f; y1 = 0.0f; }

            float run (float x) noexcept
            {
                const float y = x - x1 + r * y1;
                x1 = x;
                y1 = std::isfinite (y) ? y : 0.0f;
                return y1;
            }

            float r = 0.998f, x1 = 0.0f, y1 = 0.0f;
        };

        class MrSolidEq final : public Effect
        {
        public:
            MrSolidEq() : Effect (EffectType::mrSolidEq) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                driveGlide.prepare (sampleRate, 5.0f);
                outGlide.prepare (sampleRate, 5.0f);
                lastOversample = param (oversampleIndex) >= 0.5f;
                cached.fill (-1.0e6f);
                cachedOs = ! lastOversample;
                reset();
            }

            void reset() noexcept override
            {
                for (auto& os : oversamplers) os.clear();
                for (auto& h : hpf1) h.clear();
                for (auto& b : hpf2) b.clear();
                for (auto& b : lpf2) b.clear();
                for (auto& ch : bands) for (auto& b : ch) b.clear();
                for (auto& d : dcBlock) d.prepare (lastOversample ? sampleRate * 4.0 : sampleRate);
                driveGlide.reset();
                outGlide.reset();
                cached.fill (-1.0e6f);
            }

            int latencySamples() const noexcept override
            {
                return param (oversampleIndex) >= 0.5f ? detail::Oversampler4::latency : 0;
            }

            void process (float* left, float* right, int n, const float*, const float*, double) noexcept override
            {
                if (n <= 0 || left == nullptr || right == nullptr)
                    return;

                const bool useOs = param (oversampleIndex) >= 0.5f;
                if (useOs != lastOversample)
                {
                    lastOversample = useOs;
                    for (auto& os : oversamplers) os.clear();
                    for (auto& h : hpf1) h.clear();
                    for (auto& b : hpf2) b.clear();
                    for (auto& b : lpf2) b.clear();
                    for (auto& ch : bands) for (auto& b : ch) b.clear();
                    for (auto& d : dcBlock) d.prepare (useOs ? sampleRate * 4.0 : sampleRate);
                    cached.fill (-1.0e6f);
                }

                updateCoefficients (useOs);

                const float driveDbTarget = std::clamp (param (driveIndex), 0.0f, 18.0f);
                const float outDbTarget   = std::clamp (param (outputIndex), -18.0f, 18.0f);
                const float outTarget     = std::fabs (outDbTarget) <= 1.0e-5f ? 1.0f : dbToGain (outDbTarget);

                // Bit-transparent exact unity fast path when flat in 1x mode with 0 dB drive & output
                if (! useOs && ! anyFilterActive && driveDbTarget <= 1.0e-5f && std::fabs (outTarget - 1.0f) <= 1.0e-6f)
                {
                    const float dCheck = driveGlide.next (0.0f);
                    const float oCheck = outGlide.next (1.0f);
                    if (dCheck <= 1.0e-5f && std::fabs (oCheck - 1.0f) <= 1.0e-6f)
                    {
                        for (int i = 0; i < n; ++i)
                        {
                            left[i] = sanitize (left[i]);
                            right[i] = sanitize (right[i]);
                        }
                        return;
                    }
                }

                float* io[2] = { left, right };

                for (int i = 0; i < n; ++i)
                {
                    const float driveDb = driveGlide.next (driveDbTarget);
                    const float outGain = outGlide.next (outTarget);
                    const float driveLin = driveDb > 1.0e-4f ? dbToGain (driveDb) : 1.0f;
                    const float driveComp = 1.0f / driveLin;
                    const bool driveOn = driveDb > 1.0e-4f;

                    for (int c = 0; c < 2; ++c)
                    {
                        const auto ch = static_cast<size_t> (c);
                        float s = sanitize (io[c][i]);

                        if (useOs)
                        {
                            float up[4] {};
                            oversamplers[ch].upsample (s, up);
                            for (int k = 0; k < 4; ++k)
                                up[k] = processCoreSample (up[k], ch, driveOn, driveLin, driveComp);
                            s = oversamplers[ch].downsample (up);
                        }
                        else
                        {
                            s = processCoreSample (s, ch, driveOn, driveLin, driveComp);
                        }

                        io[c][i] = sanitize (s * outGain);
                    }
                }
            }

        private:
            float processCoreSample (float x, size_t ch, bool driveOn, float driveLin, float driveComp) noexcept
            {
                // Gain-compensated console analog input stage (strictly linear when Drive = 0 dB)
                if (driveOn)
                {
                    const float d = x * driveLin;
                    // Asymmetric console op-amp/transformer saturation with small-signal slope = 1.0
                    const float shaped = std::tanh (d * 0.72f) / 0.72f + 0.025f * (d * d) / (1.0f + std::fabs (d));
                    x = dcBlock[ch].run (shaped) * driveComp;
                }

                if (useHpf)
                    x = hpf2[ch].run (hpf1[ch].run (x));
                if (useLpf)
                    x = lpf2[ch].run (x);
                if (useLf)
                    x = bands[ch][0].run (x);
                if (useLmf)
                    x = bands[ch][1].run (x);
                if (useHmf)
                    x = bands[ch][2].run (x);
                if (useHf)
                    x = bands[ch][3].run (x);

                return x;
            }

            void updateCoefficients (bool useOs) noexcept
            {
                std::array<float, 15> now {};
                for (size_t i = 0; i < 15; ++i)
                    now[i] = param (static_cast<int> (i));

                if (now == cached && useOs == cachedOs)
                    return;
                cached = now;
                cachedOs = useOs;

                const double sr = useOs ? sampleRate * 4.0 : sampleRate;
                const double nyqSafe = sr * 0.45;
                const bool blackMode = now[modeIndex] >= 0.5f;

                useHpf = now[hpfIndex] > 20.5f;
                useLpf = now[lpfIndex] < 19900.0f && now[lpfIndex] < nyqSafe;
                useLf  = std::fabs (now[lfGainIndex])  > 1.0e-4f;
                useLmf = std::fabs (now[lmfGainIndex]) > 1.0e-4f;
                useHmf = std::fabs (now[hmfGainIndex]) > 1.0e-4f;
                useHf  = std::fabs (now[hfGainIndex])  > 1.0e-4f;
                anyFilterActive = useHpf || useLpf || useLf || useLmf || useHmf || useHf;

                const bool lfBell = now[lfBellIndex] >= 0.5f;
                const bool hfBell = now[hfBellIndex] >= 0.5f;

                // Distinct Brown (musical broad proportional-Q) vs Black (tight surgical proportional-Q) curves
                auto propQ = [blackMode] (double baseQ, double gainDb) noexcept -> double
                {
                    const double absG = std::fabs (gainDb);
                    const double mult = blackMode ? (1.05 + 0.085 * absG) : (0.78 + 0.045 * absG);
                    return std::clamp (baseQ * mult, 0.35, 9.0);
                };

                const double lfQ  = blackMode ? (1.15 + 0.05 * std::fabs (now[lfGainIndex])) : (0.72 + 0.025 * std::fabs (now[lfGainIndex]));
                const double hfQ  = blackMode ? (1.15 + 0.05 * std::fabs (now[hfGainIndex])) : (0.72 + 0.025 * std::fabs (now[hfGainIndex]));
                const double lmfQ = propQ (now[lmfQIndex], now[lmfGainIndex]);
                const double hmfQ = propQ (now[hmfQIndex], now[hmfGainIndex]);

                // Black mode uses slightly tighter corner shaping on shelves as well
                const double lfShelfHz = std::min (static_cast<double> (now[lfFreqIndex]) * (blackMode ? 0.94 : 1.08), nyqSafe);
                const double hfShelfHz = std::min (static_cast<double> (now[hfFreqIndex]) * (blackMode ? 1.06 : 0.94), nyqSafe);

                for (size_t c = 0; c < 2; ++c)
                {
                    if (useHpf)
                    {
                        const double f = std::min (static_cast<double> (now[hpfIndex]), nyqSafe);
                        hpf1[c].setCutoff (sr, f);
                        hpf2[c].highPass (sr, f, 1.0);   // 3rd-order Butterworth (18 dB/oct) pair with 1st-order pole
                    }
                    if (useLpf)
                        lpf2[c].lowPass (sr, std::min (static_cast<double> (now[lpfIndex]), nyqSafe), 0.7071);

                    if (useLf)
                    {
                        if (lfBell)
                            bands[c][0].peak (sr, std::min (static_cast<double> (now[lfFreqIndex]), nyqSafe), lfQ, now[lfGainIndex]);
                        else
                            bands[c][0].lowShelf (sr, lfShelfHz, now[lfGainIndex]);
                    }
                    if (useLmf)
                        bands[c][1].peak (sr, std::min (static_cast<double> (now[lmfFreqIndex]), nyqSafe), lmfQ, now[lmfGainIndex]);
                    if (useHmf)
                        bands[c][2].peak (sr, std::min (static_cast<double> (now[hmfFreqIndex]), nyqSafe), hmfQ, now[hmfGainIndex]);
                    if (useHf)
                    {
                        if (hfBell)
                            bands[c][3].peak (sr, std::min (static_cast<double> (now[hfFreqIndex]), nyqSafe), hfQ, now[hfGainIndex]);
                        else
                            bands[c][3].highShelf (sr, hfShelfHz, now[hfGainIndex]);
                    }
                }
            }

            double sampleRate = 48000.0;
            bool lastOversample = false;
            bool cachedOs = true;
            std::array<float, 15> cached {};
            bool useHpf = false, useLpf = false, useLf = false, useLmf = false, useHmf = false, useHf = false;
            bool anyFilterActive = false;

            std::array<detail::Oversampler4, 2> oversamplers {};
            std::array<OnePoleHpf, 2> hpf1 {};
            std::array<detail::Biquad, 2> hpf2 {};
            std::array<detail::Biquad, 2> lpf2 {};
            std::array<std::array<detail::Biquad, 4>, 2> bands {};
            std::array<DcBlocker, 2> dcBlock {};

            detail::Glide driveGlide {};
            detail::Glide outGlide {};
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "mode",       "Curve",           "",   0.0f,     1.0f,     0.0f, false, false, "Brown|Black" },
            ParamSpec { "hpfHz",      "HPF",             "Hz", 20.0f,    350.0f,   20.0f, true },
            ParamSpec { "lpfHz",      "LPF",             "Hz", 3000.0f,  20000.0f, 20000.0f, true },
            ParamSpec { "lfGain",     "LF Gain",         "dB", -15.0f,   15.0f,    0.0f },
            ParamSpec { "lfFreq",     "LF Freq",         "Hz", 30.0f,    450.0f,   80.0f, true },
            ParamSpec { "lfBell",     "LF Bell",         "",   0.0f,     1.0f,     0.0f, false, true },
            ParamSpec { "lmfGain",    "LMF Gain",        "dB", -15.0f,   15.0f,    0.0f },
            ParamSpec { "lmfFreq",    "LMF Freq",        "Hz", 200.0f,   2500.0f,  500.0f, true },
            ParamSpec { "lmfQ",       "LMF Q",           "",   0.4f,     4.0f,     1.2f, true },
            ParamSpec { "hmfGain",    "HMF Gain",        "dB", -15.0f,   15.0f,    0.0f },
            ParamSpec { "hmfFreq",    "HMF Freq",        "Hz", 600.0f,   7000.0f,  2500.0f, true },
            ParamSpec { "hmfQ",       "HMF Q",           "",   0.4f,     4.0f,     1.2f, true },
            ParamSpec { "hfGain",     "HF Gain",         "dB", -15.0f,   15.0f,    0.0f },
            ParamSpec { "hfFreq",     "HF Freq",         "Hz", 1500.0f,  16000.0f, 10000.0f, true },
            ParamSpec { "hfBell",     "HF Bell",         "",   0.0f,     1.0f,     0.0f, false, true },
            ParamSpec { "driveDb",    "Drive",           "dB", 0.0f,     18.0f,    0.0f },
            ParamSpec { "outputDb",   "Output",          "dB", -18.0f,   18.0f,    0.0f },
            ParamSpec { "oversample", "4x oversampling", "",   0.0f,     1.0f,     0.0f, false, true }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrSolidEq>();
    }
}
