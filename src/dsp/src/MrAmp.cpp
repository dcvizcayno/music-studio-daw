#include <ms/dsp/MrAmp.h>

#include "Biquad.h"
#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::dsp::mrAmp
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

        /** One-pole DC blocker for asymmetric tube waveshaper stages. */
        struct DcBlocker
        {
            void prepare (double sr, double fc = 18.0) noexcept
            {
                r = static_cast<float> (std::clamp (1.0 - (kTwoPi * fc / std::max (8000.0, sr)), 0.90, 0.9997));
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

            float r = 0.998f;
            float x1 = 0.0f;
            float y1 = 0.0f;
        };

        /** Smooth asymmetric triode waveshaper: soft positive grid compression + warm even-harmonic bias. */
        [[nodiscard]] float triodeShape (float x, float bias, float asym) noexcept
        {
            const float shifted = x + bias;
            const float shaped = shifted >= 0.0f
                ? std::tanh (shifted * (1.0f + asym)) / (1.0f + asym * 0.5f)
                : std::tanh (shifted);
            const float zeroRef = bias >= 0.0f
                ? std::tanh (bias * (1.0f + asym)) / (1.0f + asym * 0.5f)
                : std::tanh (bias);
            return shaped - zeroRef;
        }

        class MrAmp final : public Effect
        {
        public:
            MrAmp() : Effect (EffectType::mrAmp) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                inGlide.prepare (sampleRate, 5.0f);
                driveGlide.prepare (sampleRate, 5.0f);
                outGlide.prepare (sampleRate, 5.0f);
                cabMixGlide.prepare (sampleRate, 5.0f);
                cachedMode = -1;
                cachedCab = -1;
                cachedBass = cachedMid = cachedTreble = cachedPres = -1.0e6f;
                lastOversample = param (oversampleIndex) >= 0.5f;
                reset();
            }

            void reset() noexcept override
            {
                for (auto& os : oversamplers) os.clear();
                for (auto& ch : preHpf) ch.clear();
                for (auto& ch : preMid) ch.clear();
                for (auto& ch : stage1Dc) ch.reset();
                for (auto& ch : stage2Dc) ch.reset();
                for (auto& ch : postDc) ch.reset();
                for (auto& ch : toneStack) for (auto& b : ch) b.clear();
                for (auto& ch : cabFilters) for (auto& b : ch) b.clear();
                inGlide.reset();
                driveGlide.reset();
                outGlide.reset();
                cabMixGlide.reset();
            }

            int latencySamples() const noexcept override
            {
                return param (oversampleIndex) >= 0.5f ? detail::Oversampler4::latency : 0;
            }

            void process (float* left, float* right, int n, const float*, const float*, double) noexcept override
            {
                if (n <= 0 || left == nullptr || right == nullptr)
                    return;

                const int mode = std::clamp (static_cast<int> (std::lround (param (modeIndex))), 0, 2);
                const bool useOs = param (oversampleIndex) >= 0.5f;
                const int cabModel = std::clamp (static_cast<int> (std::lround (param (cabModelIndex))), 0, 3);
                const float cabMixTarget = param (cabBypassIndex) >= 0.5f ? 0.0f : 1.0f;

                if (useOs != lastOversample)
                {
                    lastOversample = useOs;
                    for (auto& os : oversamplers) os.clear();
                    for (auto& d : stage1Dc) d.prepare (useOs ? sampleRate * 4.0 : sampleRate, 18.0);
                    for (auto& d : stage2Dc) d.prepare (useOs ? sampleRate * 4.0 : sampleRate, 18.0);
                }

                updatePreFilters (mode, useOs);
                updateToneStack();
                updateCabinet (cabModel);

                const float inTarget = dbToGain (std::clamp (param (inputIndex), -18.0f, 18.0f));
                const float driveTarget = std::clamp (param (driveIndex), 0.0f, 1.0f);
                const float outTarget = dbToGain (std::clamp (param (outputIndex), -24.0f, 12.0f));

                float* io[2] = { left, right };

                for (int i = 0; i < n; ++i)
                {
                    const float inGain = inGlide.next (inTarget);
                    const float drive = driveGlide.next (driveTarget);
                    const float outGain = outGlide.next (outTarget);
                    const float cabMix = cabMixGlide.next (cabMixTarget);

                    for (int c = 0; c < 2; ++c)
                    {
                        const auto ch = static_cast<size_t> (c);
                        float x = sanitize (io[c][i]) * inGain;

                        // Pre-shaping input filter (tighten low strings + subtle voicing push)
                        x = preHpf[ch].run (x);
                        x = preMid[ch].run (x);

                        // Nonlinear tube amp core (4x oversampled or 1x direct)
                        if (useOs)
                        {
                            float up[4] {};
                            oversamplers[ch].upsample (x, up);
                            for (int k = 0; k < 4; ++k)
                                up[k] = runAmpCore (up[k], mode, drive, ch);
                            x = oversamplers[ch].downsample (up);
                        }
                        else
                        {
                            x = runAmpCore (x, mode, drive, ch);
                        }

                        // Remove any residual DC offset from asymmetric power-stage clipping (even with Cab Bypass)
                        x = postDc[ch].run (x);

                        // Passive-inspired 3-band Tone Stack + Presence
                        for (auto& b : toneStack[ch])
                            x = b.run (x);

                        // Original built-in speaker cabinet filter with click-free Cab Bypass crossfade
                        float cabOut = x;
                        for (auto& b : cabFilters[ch])
                            cabOut = b.run (cabOut);

                        const float finalSample = (x * (1.0f - cabMix) + cabOut * cabMix) * outGain;
                        io[c][i] = sanitize (finalSample);
                    }
                }
            }

        private:
            float runAmpCore (float x, int mode, float drive, size_t ch) noexcept
            {
                if (mode == 0)
                {
                    // Clean: high-headroom single triode stage with warm compression at high drive
                    const float g1 = 1.0f + drive * 3.4f;
                    float s = triodeShape (x * g1, 0.05f, 0.14f);
                    s = stage1Dc[ch].run (s);
                    // Calibrated makeup so clean output sits naturally around unity
                    return s / (0.85f + 0.55f * drive);
                }
                if (mode == 1)
                {
                    // Edge: touch-sensitive dual-stage british/tweed crunch
                    const float g1 = 1.4f + drive * 4.8f;
                    const float g2 = 1.1f + drive * 2.2f;
                    float s = triodeShape (x * g1, 0.10f, 0.24f);
                    s = stage1Dc[ch].run (s);
                    s = triodeShape (s * g2, -0.06f, 0.18f);
                    s = stage2Dc[ch].run (s);
                    return s * 0.72f;
                }
                // Driven: saturated dual-triode + power-amp soft compression
                const float g1 = 2.2f + drive * 7.5f;
                const float g2 = 1.6f + drive * 3.8f;
                float s = triodeShape (x * g1, 0.14f, 0.30f);
                s = stage1Dc[ch].run (s);
                s = triodeShape (s * g2, -0.10f, 0.26f);
                s = stage2Dc[ch].run (s);
                s = std::tanh (s * 1.35f) * 0.62f;
                return s;
            }

            void updatePreFilters (int mode, bool useOs) noexcept
            {
                if (mode == cachedMode)
                    return;
                cachedMode = mode;

                const double osRate = useOs ? sampleRate * 4.0 : sampleRate;
                const double hpfHz = mode == 2 ? 115.0 : (mode == 1 ? 88.0 : 65.0);
                const double midHz = mode == 2 ? 1350.0 : (mode == 1 ? 780.0 : 900.0);
                const double midDb = mode == 2 ? 4.5 : (mode == 1 ? 2.5 : 0.0);
                const double nyqSafe = sampleRate * 0.45;

                for (size_t c = 0; c < 2; ++c)
                {
                    preHpf[c].highPass (sampleRate, std::min (hpfHz, nyqSafe), 0.7071);
                    preMid[c].peak (sampleRate, std::min (midHz, nyqSafe), 0.9, midDb);
                    stage1Dc[c].prepare (osRate, 18.0);
                    stage2Dc[c].prepare (osRate, 18.0);
                    postDc[c].prepare (sampleRate, 15.0);
                }
            }

            void updateToneStack() noexcept
            {
                const float bass = std::clamp (param (bassIndex), 0.0f, 10.0f);
                const float mid = std::clamp (param (midIndex), 0.0f, 10.0f);
                const float treble = std::clamp (param (trebleIndex), 0.0f, 10.0f);
                const float pres = std::clamp (param (presenceIndex), 0.0f, 10.0f);

                if (bass == cachedBass && mid == cachedMid && treble == cachedTreble && pres == cachedPres)
                    return;
                cachedBass = bass;
                cachedMid = mid;
                cachedTreble = treble;
                cachedPres = pres;

                const double nyqSafe = sampleRate * 0.45;
                // Center 5.0 = 0 dB neutral; passive-inspired broad bands
                const double bassDb = (static_cast<double> (bass) - 5.0) * 1.8;      // -9 .. +9 dB
                const double midDb = (static_cast<double> (mid) - 5.0) * 1.8;        // -9 .. +9 dB
                const double trebleDb = (static_cast<double> (treble) - 5.0) * 2.0;  // -10 .. +10 dB
                const double presDb = (static_cast<double> (pres) - 5.0) * 1.2;      // -6 .. +6 dB

                for (size_t c = 0; c < 2; ++c)
                {
                    toneStack[c][0].lowShelf  (sampleRate, std::min (115.0, nyqSafe), bassDb);
                    toneStack[c][1].peak      (sampleRate, std::min (580.0, nyqSafe), 0.85, midDb);
                    toneStack[c][2].highShelf (sampleRate, std::min (2600.0, nyqSafe), trebleDb);
                    toneStack[c][3].peak      (sampleRate, std::min (4200.0, nyqSafe), 1.1, presDb);
                }
            }

            void updateCabinet (int cabModel) noexcept
            {
                if (cabModel == cachedCab)
                    return;
                cachedCab = cabModel;

                struct CabProfile
                {
                    double hpfHz, resHz, resQ, resDb, notchHz, notchQ, notchDb, biteHz, biteQ, biteDb, lpfHz, lpfQ;
                };

                static constexpr std::array<CabProfile, 4> profiles {{
                    // 0: 1x12 Open (chiming combo, warm low-mid thump)
                    { 85.0, 125.0, 1.3,  3.5,  950.0, 1.4, -3.5, 2200.0, 1.2, 2.5, 5300.0, 0.85 },
                    // 1: 2x12 Tweed (woody midrange bark, smooth top)
                    { 76.0, 108.0, 1.2,  3.0, 3600.0, 1.8, -3.5, 1600.0, 1.1, 3.5, 4800.0, 0.90 },
                    // 2: 4x12 Vintage (big closed-back punch + classic upper-mid cut)
                    { 68.0, 100.0, 1.4,  4.5,  460.0, 1.3, -4.5, 2500.0, 1.3, 4.0, 5050.0, 1.00 },
                    // 3: 4x12 Tight (focused low end + crisp modern presence)
                    { 94.0, 118.0, 1.4,  3.0,  620.0, 1.4, -4.0, 3050.0, 1.3, 3.5, 5700.0, 0.92 }
                }};

                const auto& p = profiles[static_cast<size_t> (std::clamp (cabModel, 0, 3))];
                const double nyqSafe = sampleRate * 0.44;

                for (size_t c = 0; c < 2; ++c)
                {
                    cabFilters[c][0].highPass (sampleRate, std::min (p.hpfHz, nyqSafe), 0.78);
                    cabFilters[c][1].peak     (sampleRate, std::min (p.resHz, nyqSafe), p.resQ, p.resDb);
                    cabFilters[c][2].peak     (sampleRate, std::min (p.notchHz, nyqSafe), p.notchQ, p.notchDb);
                    cabFilters[c][3].peak     (sampleRate, std::min (p.biteHz, nyqSafe), p.biteQ, p.biteDb);
                    cabFilters[c][4].lowPass  (sampleRate, std::min (p.lpfHz, nyqSafe), p.lpfQ);
                    cabFilters[c][5].lowPass  (sampleRate, std::min (p.lpfHz * 1.12, nyqSafe), 0.72);
                }
            }

            double sampleRate = 48000.0;
            bool lastOversample = true;
            int cachedMode = -1;
            int cachedCab = -1;
            float cachedBass = -1.0e6f, cachedMid = -1.0e6f, cachedTreble = -1.0e6f, cachedPres = -1.0e6f;

            std::array<detail::Oversampler4, 2> oversamplers {};
            std::array<detail::Biquad, 2> preHpf {};
            std::array<detail::Biquad, 2> preMid {};
            std::array<DcBlocker, 2> stage1Dc {};
            std::array<DcBlocker, 2> stage2Dc {};
            std::array<DcBlocker, 2> postDc {};
            std::array<std::array<detail::Biquad, 4>, 2> toneStack {};
            std::array<std::array<detail::Biquad, 6>, 2> cabFilters {};

            detail::Glide inGlide {};
            detail::Glide driveGlide {};
            detail::Glide outGlide {};
            detail::Glide cabMixGlide {};
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "mode",       "Voicing",         "",   0.0f,   2.0f,  1.0f, false, false, "Clean|Edge|Driven" },
            ParamSpec { "inputDb",    "Input",           "dB", -18.0f, 18.0f, 0.0f },
            ParamSpec { "drive",      "Drive",           "%",  0.0f,   1.0f,  0.45f },
            ParamSpec { "bass",       "Bass",            "",   0.0f,  10.0f,  5.0f },
            ParamSpec { "mid",        "Mid",             "",   0.0f,  10.0f,  5.0f },
            ParamSpec { "treble",     "Treble",          "",   0.0f,  10.0f,  5.0f },
            ParamSpec { "presence",   "Presence",        "",   0.0f,  10.0f,  5.0f },
            ParamSpec { "cabModel",   "Cabinet",         "",   0.0f,   3.0f,  0.0f, false, false,
                        "1x12 Open|2x12 Tweed|4x12 Vintage|4x12 Tight" },
            ParamSpec { "cabBypass",  "Cab bypass",      "",   0.0f,   1.0f,  0.0f, false, true },
            ParamSpec { "oversample", "4x oversampling", "",   0.0f,   1.0f,  1.0f, false, true },
            ParamSpec { "outputDb",   "Output",          "dB", -24.0f, 12.0f, 0.0f }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrAmp>();
    }
}
