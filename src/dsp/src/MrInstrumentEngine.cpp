#include "ms/dsp/MrInstrumentEngine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ms::dsp::mrinstruments
{
    namespace
    {
        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kTwoPi = 6.28318530717958647692f;

        inline float sanitize (float x) noexcept
        {
            if (! std::isfinite (x)) return 0.0f;
            if (std::abs (x) < 1.0e-20f) return 0.0f;
            return x;
        }

        inline float midiToHz (float midi) noexcept
        {
            return 440.0f * std::pow (2.0f, (midi - 69.0f) / 12.0f);
        }

        inline float polyBlep (float t, float dt) noexcept
        {
            if (dt <= 0.0f) return 0.0f;
            if (t < dt)
            {
                const float x = t / dt;
                return x + x - x * x - 1.0f;
            }
            if (t > 1.0f - dt)
            {
                const float x = (t - 1.0f) / dt;
                return x * x + x + x + 1.0f;
            }
            return 0.0f;
        }

        // Precomputed immutable band-limited mip-mapped wavetable bank: 8 morph frames x 8 mip levels x 256 samples.
        struct WavetableBank
        {
            static constexpr int kFrames = 8;
            static constexpr int kMips = 8;
            static constexpr int kSize = 256;
            float data[kFrames][kMips][kSize] {};

            WavetableBank()
            {
                // Max harmonics per mip level: 64, 32, 16, 10, 6, 4, 2, 1
                constexpr int maxHarm[kMips] { 64, 32, 16, 10, 6, 4, 2, 1 };
                for (int f = 0; f < kFrames; ++f)
                {
                    for (int m = 0; m < kMips; ++m)
                    {
                        float peak = 0.0f;
                        for (int i = 0; i < kSize; ++i)
                        {
                            const float ph = kTwoPi * static_cast<float> (i) / static_cast<float> (kSize);
                            float s = 0.0f;
                            const int H = maxHarm[m];
                            for (int h = 1; h <= H; ++h)
                            {
                                float amp = 0.0f;
                                const float hf = static_cast<float> (h);
                                switch (f)
                                {
                                    case 0: // Pure warm pad (sine + soft 2nd/3rd)
                                        amp = (h == 1) ? 1.0f : (h == 2 ? 0.35f : (h == 3 ? 0.14f : 0.0f));
                                        break;
                                    case 1: // Warm saw-like
                                        amp = 1.0f / (hf * (1.0f + 0.08f * hf));
                                        break;
                                    case 2: // Hollow glass (odd harmonics + bell 5th)
                                        amp = (h % 2 == 1) ? (1.0f / (hf * hf)) : (h == 4 ? 0.25f : 0.0f);
                                        break;
                                    case 3: // Choir formant-like cluster
                                        amp = std::exp (-0.18f * (hf - 1.0f)) * (0.65f + 0.35f * std::cos (hf * 1.1f));
                                        break;
                                    case 4: // Bright modern wavetable
                                        amp = (1.0f / std::sqrt (hf)) * (0.6f + 0.4f * std::sin (hf * 0.7f));
                                        break;
                                    case 5: // Metallic shimmer
                                        amp = ((h == 1 || h == 2 || h == 5 || h == 7 || h == 11 || h == 13) ? 0.8f / std::sqrt (hf) : 0.06f / hf);
                                        break;
                                    case 6: // Deep vocal/digital wave
                                        amp = (h == 1 ? 0.9f : 0.0f) + std::exp (-0.25f * std::abs (hf - 4.0f)) * 0.55f
                                              + std::exp (-0.20f * std::abs (hf - 9.0f)) * 0.30f;
                                        break;
                                    case 7: // Rich sawtooth + octave shimmer
                                    default:
                                        amp = (1.0f / hf) * (h % 2 == 0 ? 1.15f : 0.85f);
                                        break;
                                }
                                s += amp * std::sin (ph * hf);
                            }
                            data[f][m][i] = s;
                            peak = std::max (peak, std::abs (s));
                        }
                        if (peak > 1.0e-5f)
                        {
                            const float inv = 0.9f / peak;
                            for (int i = 0; i < kSize; ++i)
                                data[f][m][i] *= inv;
                        }
                    }
                }
            }
        };

        const WavetableBank& wavetableBank() noexcept
        {
            static const WavetableBank bank;
            return bank;
        }
    }

    // =========================================================================
    // 22-Mode Post-Mix Stereo Bus Filter
    // =========================================================================

    void PostFilter::prepare (double sampleRate)
    {
        sr = std::clamp (sampleRate, 8000.0, 192000.0);
        reset();
        updateCoeffs();
    }

    void PostFilter::reset() noexcept
    {
        lp1L = lp1R = 0.0f;
        svf1L.reset(); svf1R.reset();
        svf2L.reset(); svf2R.reset();
        bqL.reset();   bqR.reset();
        apL.fill (0.0f); apR.fill (0.0f);
        phaserFbL = phaserFbR = 0.0f;
        lfoPhase = 0.0f;
        v1L.reset(); v1R.reset(); v2L.reset(); v2R.reset();
        combL.fill (0.0f); combR.fill (0.0f);
        combIdx = 0;
    }

    void PostFilter::setParameters (int m, float cutoffHz, float resonance, float gDb) noexcept
    {
        mode = std::clamp (m, 0, postFilterCount - 1);
        const float maxHz = static_cast<float> (sr * 0.44);
        cutoff = std::isfinite (cutoffHz) ? std::clamp (cutoffHz, 25.0f, maxHz) : std::min (12000.0f, maxHz);
        res = std::isfinite (resonance) ? std::clamp (resonance, 0.0f, 0.92f) : 0.15f;
        gainDb = std::isfinite (gDb) ? std::clamp (gDb, -18.0f, 18.0f) : 0.0f;
        updateCoeffs();
    }

    void PostFilter::updateCoeffs() noexcept
    {
        const float fs = static_cast<float> (sr);
        const float fc = std::clamp (cutoff, 25.0f, fs * 0.44f);
        g = std::tan (kPi * fc / fs);
        const float q = 0.7071f + res * 7.5f;
        k = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
        lp1Coeff = std::clamp (1.0f - std::exp (-kTwoPi * fc / fs), 0.0005f, 0.98f);

        // RBJ biquad coefficients for shelves, notch, peak, allpass
        const float w0 = kTwoPi * fc / fs;
        const float cosW = std::cos (w0);
        const float sinW = std::sin (w0);
        const float A = std::pow (10.0f, (gainDb == 0.0f ? (mode == 11 || mode == 12 || mode == 14 ? 4.5f : 0.0f) : gainDb) / 40.0f);
        const float alpha = sinW / (2.0f * std::max (0.5f, q));
        float nb0 = 1.0f, nb1 = 0.0f, nb2 = 0.0f, na0 = 1.0f, na1 = 0.0f, na2 = 0.0f;

        if (mode == 11) // lowShelf
        {
            const float sq = 2.0f * std::sqrt (A) * alpha;
            nb0 = A * ((A + 1.0f) - (A - 1.0f) * cosW + sq);
            nb1 = 2.0f * A * ((A - 1.0f) - (A + 1.0f) * cosW);
            nb2 = A * ((A + 1.0f) - (A - 1.0f) * cosW - sq);
            na0 = (A + 1.0f) + (A - 1.0f) * cosW + sq;
            na1 = -2.0f * ((A - 1.0f) + (A + 1.0f) * cosW);
            na2 = (A + 1.0f) + (A - 1.0f) * cosW - sq;
        }
        else if (mode == 12) // highShelf
        {
            const float sq = 2.0f * std::sqrt (A) * alpha;
            nb0 = A * ((A + 1.0f) + (A - 1.0f) * cosW + sq);
            nb1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cosW);
            nb2 = A * ((A + 1.0f) + (A - 1.0f) * cosW - sq);
            na0 = (A + 1.0f) - (A - 1.0f) * cosW + sq;
            na1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * cosW);
            na2 = (A + 1.0f) - (A - 1.0f) * cosW - sq;
        }
        else if (mode == 13) // notch
        {
            nb0 = 1.0f; nb1 = -2.0f * cosW; nb2 = 1.0f;
            na0 = 1.0f + alpha; na1 = -2.0f * cosW; na2 = 1.0f - alpha;
        }
        else if (mode == 14) // peak
        {
            nb0 = 1.0f + alpha * A; nb1 = -2.0f * cosW; nb2 = 1.0f - alpha * A;
            na0 = 1.0f + alpha / A; na1 = -2.0f * cosW; na2 = 1.0f - alpha / A;
        }
        else if (mode == 21) // allpass
        {
            nb0 = 1.0f - alpha; nb1 = -2.0f * cosW; nb2 = 1.0f + alpha;
            na0 = 1.0f + alpha; na1 = -2.0f * cosW; na2 = 1.0f - alpha;
        }
        const float invA0 = 1.0f / std::max (1.0e-6f, na0);
        b0 = nb0 * invA0; b1 = nb1 * invA0; b2 = nb2 * invA0;
        ba1 = na1 * invA0; ba2 = na2 * invA0;
    }

    void PostFilter::processSample (float& left, float& right) noexcept
    {
        auto runSvf = [&] (SvfStage& st, float x, float& lp, float& bp, float& hp) noexcept
        {
            const float v3 = x - st.ic2;
            const float v1 = a1 * st.ic1 + a2 * v3;
            const float v2 = st.ic2 + a2 * st.ic1 + a3 * v3;
            st.ic1 = sanitize (2.0f * v1 - st.ic1);
            st.ic2 = sanitize (2.0f * v2 - st.ic2);
            lp = v2;
            bp = v1;
            hp = x - k * v1 - v2;
        };

        auto runBiquad = [&] (BiquadState& st, float x) noexcept
        {
            const float y = b0 * x + st.z1;
            st.z1 = sanitize (b1 * x - ba1 * y + st.z2);
            st.z2 = sanitize (b2 * x - ba2 * y);
            return y;
        };

        float lpL = 0.0f, bpL = 0.0f, hpL = 0.0f;
        float lpR = 0.0f, bpR = 0.0f, hpR = 0.0f;

        switch (mode)
        {
            case 0: // lp6
                lp1L = sanitize (lp1L + lp1Coeff * (left - lp1L));
                lp1R = sanitize (lp1R + lp1Coeff * (right - lp1R));
                left = lp1L; right = lp1R;
                break;
            case 1: // lp12a (clean SVF)
                runSvf (svf1L, left, lpL, bpL, hpL);
                runSvf (svf1R, right, lpR, bpR, hpR);
                left = lpL; right = lpR;
                break;
            case 2: // lp12b (warm saturated SVF)
                runSvf (svf1L, std::tanh (left * 1.15f), lpL, bpL, hpL);
                runSvf (svf1R, std::tanh (right * 1.15f), lpR, bpR, hpR);
                left = lpL * 0.92f; right = lpR * 0.92f;
                break;
            case 3: // lp24a (24 dB ladder)
                runSvf (svf1L, left, lpL, bpL, hpL);
                runSvf (svf2L, lpL, lpL, bpL, hpL);
                runSvf (svf1R, right, lpR, bpR, hpR);
                runSvf (svf2R, lpR, lpR, bpR, hpR);
                left = lpL; right = lpR;
                break;
            case 4: // lp24b (driven 24 dB)
                runSvf (svf1L, std::tanh (left * 1.3f), lpL, bpL, hpL);
                runSvf (svf2L, std::tanh (lpL * 1.15f), lpL, bpL, hpL);
                runSvf (svf1R, std::tanh (right * 1.3f), lpR, bpR, hpR);
                runSvf (svf2R, std::tanh (lpR * 1.15f), lpR, bpR, hpR);
                left = lpL * 0.85f; right = lpR * 0.85f;
                break;
            case 5: // hp6
                lp1L = sanitize (lp1L + lp1Coeff * (left - lp1L));
                lp1R = sanitize (lp1R + lp1Coeff * (right - lp1R));
                left -= lp1L; right -= lp1R;
                break;
            case 6: // hp12a
                runSvf (svf1L, left, lpL, bpL, hpL);
                runSvf (svf1R, right, lpR, bpR, hpR);
                left = hpL; right = hpR;
                break;
            case 7: // hp12b (resonant warm HP)
                runSvf (svf1L, std::tanh (left * 1.1f), lpL, bpL, hpL);
                runSvf (svf1R, std::tanh (right * 1.1f), lpR, bpR, hpR);
                left = hpL + bpL * 0.15f * res;
                right = hpR + bpR * 0.15f * res;
                break;
            case 8: // hp24
                runSvf (svf1L, left, lpL, bpL, hpL);
                runSvf (svf2L, hpL, lpL, bpL, hpL);
                runSvf (svf1R, right, lpR, bpR, hpR);
                runSvf (svf2R, hpR, lpR, bpR, hpR);
                left = hpL; right = hpR;
                break;
            case 9: // bp12a (constant gain)
                runSvf (svf1L, left, lpL, bpL, hpL);
                runSvf (svf1R, right, lpR, bpR, hpR);
                left = bpL * k; right = bpR * k;
                break;
            case 10: // bp12b (peak gain)
                runSvf (svf1L, left, lpL, bpL, hpL);
                runSvf (svf1R, right, lpR, bpR, hpR);
                left = bpL; right = bpR;
                break;
            case 11: // lowShelf
            case 12: // highShelf
            case 13: // notch
            case 14: // peak
            case 21: // allpass
                left = runBiquad (bqL, left);
                right = runBiquad (bqR, right);
                break;
            case 15: // phaserA (4-stage)
            case 16: // phaserB (6-stage)
            case 17: // phaserC (deep 6-stage + LFO)
            {
                const int stages = (mode == 15) ? 4 : 6;
                const float lfoRate = (mode == 17) ? 0.65f : 0.25f;
                lfoPhase += lfoRate / static_cast<float> (sr);
                if (lfoPhase >= 1.0f) lfoPhase -= 1.0f;
                const float sweep = (mode == 17) ? (0.4f + 0.6f * (0.5f + 0.5f * std::sin (kTwoPi * lfoPhase))) : 1.0f;
                const float fc = std::clamp (cutoff * sweep, 80.0f, static_cast<float> (sr * 0.35));
                const float t = std::tan (kPi * fc / static_cast<float> (sr));
                const float c = (t - 1.0f) / (t + 1.0f);
                const float fb = std::clamp (0.25f + res * (mode == 17 ? 0.55f : 0.42f), 0.0f, 0.78f);
                float xL = left + phaserFbL * fb;
                float xR = right + phaserFbR * fb;
                for (int s = 0; s < stages; ++s)
                {
                    const float yL = c * xL + apL[static_cast<size_t> (s)];
                    apL[static_cast<size_t> (s)] = sanitize (xL - c * yL);
                    xL = yL;
                    const float yR = c * xR + apR[static_cast<size_t> (s)];
                    apR[static_cast<size_t> (s)] = sanitize (xR - c * yR);
                    xR = yR;
                }
                phaserFbL = sanitize (std::tanh (xL));
                phaserFbR = sanitize (std::tanh (xR));
                left = 0.5f * (left + xL);
                right = 0.5f * (right + xR);
                break;
            }
            case 18: // moving vowel (dual formant bandpass morphing A-E-I-O-U)
            {
                const float morph = std::clamp ((std::log2 (std::max (40.0f, cutoff) / 40.0f)) / 9.0f, 0.0f, 1.0f) * 4.0f;
                static constexpr float f1Tbl[5] { 730.0f, 530.0f, 270.0f, 570.0f, 300.0f };
                static constexpr float f2Tbl[5] { 1090.0f, 1840.0f, 2290.0f, 840.0f, 870.0f };
                const int idx = std::clamp (static_cast<int> (morph), 0, 3);
                const float frac = morph - static_cast<float> (idx);
                const float f1 = std::clamp (f1Tbl[idx] + frac * (f1Tbl[idx + 1] - f1Tbl[idx]), 120.0f, static_cast<float> (sr * 0.4));
                const float f2 = std::clamp (f2Tbl[idx] + frac * (f2Tbl[idx + 1] - f2Tbl[idx]), 250.0f, static_cast<float> (sr * 0.4));
                const float kv = 1.0f / (3.0f + res * 5.0f);
                auto runF = [&] (SvfStage& st, float x, float freq) noexcept
                {
                    const float gv = std::tan (kPi * freq / static_cast<float> (sr));
                    const float a1v = 1.0f / (1.0f + gv * (gv + kv));
                    const float a2v = gv * a1v;
                    const float a3v = gv * a2v;
                    const float v3 = x - st.ic2;
                    const float v1 = a1v * st.ic1 + a2v * v3;
                    const float v2 = st.ic2 + a2v * st.ic1 + a3v * v3;
                    st.ic1 = sanitize (2.0f * v1 - st.ic1);
                    st.ic2 = sanitize (2.0f * v2 - st.ic2);
                    return v1;
                };
                left = 0.65f * runF (v1L, left, f1) + 0.45f * runF (v2L, left, f2);
                right = 0.65f * runF (v1R, right, f1) + 0.45f * runF (v2R, right, f2);
                break;
            }
            case 19: // combPos
            case 20: // combNeg
            {
                const int delaySamps = std::clamp (static_cast<int> (sr / std::max (60.0f, cutoff)), 2, static_cast<int> (combL.size()) - 2);
                const int readIdx = (combIdx - delaySamps + static_cast<int> (combL.size())) & (static_cast<int> (combL.size()) - 1);
                const float sign = (mode == 19) ? 1.0f : -1.0f;
                const float fb = sign * (0.25f + res * 0.58f);
                const float dL = combL[static_cast<size_t> (readIdx)];
                const float dR = combR[static_cast<size_t> (readIdx)];
                const float outL = sanitize (left + dL * fb);
                const float outR = sanitize (right + dR * fb);
                combL[static_cast<size_t> (combIdx)] = std::tanh (outL);
                combR[static_cast<size_t> (combIdx)] = std::tanh (outR);
                combIdx = (combIdx + 1) & (static_cast<int> (combL.size()) - 1);
                left = outL * 0.72f;
                right = outR * 0.72f;
                break;
            }
            default:
                break;
        }
        left = sanitize (left);
        right = sanitize (right);
    }

    // =========================================================================
    // Unified Real-Time MrInstrumentEngine
    // =========================================================================

    MrInstrumentEngine::MrInstrumentEngine()
    {
        (void) wavetableBank();   // precompute band-limited tables outside audio callback
        pendingParams.slots[0] = live;
        pendingParams.slots[1] = live;
    }

    MrInstrumentEngine::~MrInstrumentEngine() = default;

    void MrInstrumentEngine::prepare (double sr, int /*maxBlockSize*/)
    {
        sampleRate = std::clamp (sr, 8000.0, 192000.0);
        postFilter.prepare (sampleRate);
        stringPool.assign (static_cast<size_t> (maxVoices * stringBufSize), 0.0f);
        for (int i = 0; i < maxVoices; ++i)
            voices[static_cast<size_t> (i)].voiceIndex = i;

        const size_t echoMax = static_cast<size_t> (std::ceil (sampleRate * 2.1)) + 16;
        echoBufL.assign (echoMax, 0.0f);
        echoBufR.assign (echoMax, 0.0f);
        echoPos = 0;
        echoLpL = echoLpR = 0.0f;

        // Prime-ish FDN reverb delay lengths scaled to sampleRate
        constexpr double baseMs[4] { 29.7, 37.1, 41.3, 47.9 };
        for (size_t i = 0; i < 4; ++i)
        {
            const size_t len = static_cast<size_t> (std::max (32.0, std::round (baseMs[i] * 0.001 * sampleRate * 1.8))) + 16;
            revLines[i].assign (len, 0.0f);
            revPos[i] = 0;
            revLp[i] = 0.0f;
        }

        panic();
    }

    void MrInstrumentEngine::setParams (const EngineParams& params) noexcept
    {
        const int next = 1 - pendingParams.activeIndex.load (std::memory_order_relaxed);
        pendingParams.slots[next] = params;
        pendingParams.activeIndex.store (next, std::memory_order_release);
        paramsDirty.store (true, std::memory_order_release);
    }

    void MrInstrumentEngine::setSampleZones (std::shared_ptr<const std::vector<SharedSampleZone>> zones)
    {
        activeZones = std::move (zones);
    }

    void MrInstrumentEngine::pullPendingParams() noexcept
    {
        if (! paramsDirty.exchange (false, std::memory_order_acquire))
            return;
        const int idx = pendingParams.activeIndex.load (std::memory_order_acquire);
        live = pendingParams.slots[idx];
        postFilter.setParameters (live.postFilterMode, live.postFilterCutoffHz, live.postFilterRes, live.postFilterGainDb);
    }

    float MrInstrumentEngine::nextNoise (std::uint32_t& state) noexcept
    {
        if (state == 0) state = 0x9e3779b9u;
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<float> (static_cast<std::int32_t> (state)) * (1.0f / 2147483648.0f);
    }

    MrInstrumentEngine::Voice* MrInstrumentEngine::allocateVoice (int midiNote) noexcept
    {
        const int cap = std::clamp (live.voiceCap + (live.quality == 2 ? 6 : (live.quality == 1 ? 2 : 0)), 1, maxVoices);

        // Retrigger duplicate key cleanly for mono/low-poly bass & 808 or percussion choke.
        if (cap <= 2)
        {
            for (int i = 0; i < cap; ++i)
                if (! voices[static_cast<size_t> (i)].active)
                    return &voices[static_cast<size_t> (i)];
            totalSteals.fetch_add (1, std::memory_order_relaxed);
            return &voices[0];
        }

        // 1. Free voice first.
        for (int i = 0; i < cap; ++i)
            if (! voices[static_cast<size_t> (i)].active)
                return &voices[static_cast<size_t> (i)];

        // 2. Steal quietest released voice first (click-free ramp).
        Voice* bestRel = nullptr;
        for (int i = 0; i < cap; ++i)
        {
            auto& v = voices[static_cast<size_t> (i)];
            if (v.ampStage == EnvStage::release)
                if (bestRel == nullptr || v.ampEnv < bestRel->ampEnv)
                    bestRel = &v;
        }
        if (bestRel != nullptr)
        {
            totalSteals.fetch_add (1, std::memory_order_relaxed);
            return bestRel;
        }

        // 3. Otherwise steal same-note oldest or overall oldest voice.
        Voice* oldest = &voices[0];
        for (int i = 1; i < cap; ++i)
        {
            auto& v = voices[static_cast<size_t> (i)];
            if (v.key == midiNote && oldest->key != midiNote)
                oldest = &v;
            else if (v.age > oldest->age)
                oldest = &v;
        }
        totalSteals.fetch_add (1, std::memory_order_relaxed);
        return oldest;
    }

    void MrInstrumentEngine::noteOn (int midiNote, float velocity) noexcept
    {
        pullPendingParams();
        if (! live.active || live.missingDefinition)
            return;
        if (velocity <= 0.0f)
        {
            noteOff (midiNote);
            return;
        }
        sleeping = false;
        quietFrames = 0;

        // Percussion hi-hat choke group (closed/pedal hat 42/44 chokes open hat 46)
        if (live.engine == EngineType::percussion && live.family == FamilyArchetype::drumKit
            && (midiNote == 42 || midiNote == 44))
        {
            for (auto& v : voices)
                if (v.active && v.chokeGroup == 1)
                {
                    v.ampStage = EnvStage::release;
                    v.ampEnv *= 0.25f;
                }
        }

        auto* v = allocateVoice (midiNote);
        if (v != nullptr)
            triggerVoice (*v, midiNote, std::clamp (velocity, 0.005f, 1.0f));
    }

    void MrInstrumentEngine::triggerVoice (Voice& v, int midiNote, float velocity) noexcept
    {
        const float prevTail = v.active ? (v.ampEnv * 0.2f) : 0.0f;
        v.active = true;
        v.sustained = false;
        v.key = midiNote;
        v.velocity = velocity;
        v.age = 0.0f;
        v.chokeGroup = (live.engine == EngineType::percussion && (midiNote == 42 || midiNote == 44 || midiNote == 46)) ? 1 : 0;

        const float pitchedKey = static_cast<float> (midiNote + live.transposeSemitones) + live.tuneCents * 0.01f;
        const float targetHz = std::clamp (midiToHz (pitchedKey), 18.0f, static_cast<float> (sampleRate * 0.42));
        v.targetFreqHz = targetHz;
        const bool shouldGlide = (lastPlayedKey >= 0) && (live.family == FamilyArchetype::sub808
                                  || live.family == FamilyArchetype::bassGuitar
                                  || live.family == FamilyArchetype::leadSynth
                                  || live.family == FamilyArchetype::bassSynth)
                                 && live.macros[3] > 0.15f;
        v.freqHz = shouldGlide ? std::clamp (midiToHz (static_cast<float> (lastPlayedKey + live.transposeSemitones)), 18.0f, static_cast<float> (sampleRate * 0.42))
                               : targetHz;
        lastPlayedKey = midiNote;

        v.phase = 0.0f;
        v.phase2 = 0.0f;
        v.phase3 = 0.0f;
        v.modPhase = 0.0f;
        v.svfIc1 = v.svfIc2 = 0.0f;
        v.bodyZ1 = v.bodyZ2 = 0.0f;
        v.stealTail = prevTail;
        v.stealRamp = prevTail > 1.0e-5f ? 0.0f : 1.0f;
        v.rng = (live.seed ^ (static_cast<std::uint32_t> (midiNote) * 2654435761u) ^ (++masterRng * 2246822519u));

        // Stereo width placement based on pitch & macro width
        const float width = (live.family == FamilyArchetype::bassGuitar || live.family == FamilyArchetype::sub808)
                                ? 0.05f : std::clamp (live.macros[6] * 0.7f, 0.0f, 0.85f);
        const float pan = std::clamp (((static_cast<float> (midiNote) - 60.0f) / 36.0f) * width, -0.8f, 0.8f);
        const float ang = (pan + 1.0f) * 0.25f * kPi;
        v.panL = std::cos (ang);
        v.panR = std::sin (ang);

        v.ampEnv = 0.0f;
        v.holdTimer = live.ampHold;
        v.ampStage = EnvStage::attack;
        v.fltEnv = 0.0f;
        v.fltStage = EnvStage::attack;

        // Modeled strings waveguide excitation
        if (live.engine == EngineType::modeledStrings && stringPool.size() >= static_cast<size_t> (maxVoices * stringBufSize))
        {
            float* sbuf = stringPool.data() + static_cast<size_t> (v.voiceIndex) * static_cast<size_t> (stringBufSize);
            const float delayLen = std::clamp (static_cast<float> (sampleRate) / std::max (24.0f, targetHz),
                                               4.0f, static_cast<float> (stringBufSize - 4));
            v.stringLen = delayLen;
            v.stringLp = 0.0f;
            const int N = std::clamp (static_cast<int> (std::ceil (delayLen)), 4, stringBufSize - 2);
            const float pickPos = std::clamp (0.08f + live.macros[2] * 0.40f, 0.06f, 0.48f);
            const int combShift = std::max (1, static_cast<int> (delayLen * pickPos));
            const float bright = 0.35f + 0.65f * velocity * (0.4f + 0.6f * live.macros[0]);
            float prev = 0.0f;
            for (int i = 0; i < N; ++i)
            {
                const float raw = nextNoise (v.rng);
                prev = prev + bright * (raw - prev);
                sbuf[static_cast<size_t> (i)] = prev;
            }
            // Pick-position comb shaping
            for (int i = N - 1; i >= combShift; --i)
                sbuf[static_cast<size_t> (i)] -= 0.72f * sbuf[static_cast<size_t> (i - combShift)];
            // Place write pointer right after excitation so sample 0 reads index 0..N-1 immediately.
            v.stringPos = N % stringBufSize;
        }

        // Multisample zone lookup (if real cleared zones are loaded)
        v.zoneIndex = -1;
        v.samplePos = 0.0;
        if (live.engine == EngineType::multisample && activeZones != nullptr && ! activeZones->empty())
        {
            const int vel127 = std::clamp (static_cast<int> (std::round (velocity * 127.0f)), 1, 127);
            for (size_t i = 0; i < activeZones->size(); ++i)
            {
                const auto& z = (*activeZones)[i];
                if (! z.releaseTrigger && midiNote >= z.lowKey && midiNote <= z.highKey
                    && vel127 >= z.lowVel && vel127 <= z.highVel && z.left != nullptr && ! z.left->empty())
                {
                    v.zoneIndex = static_cast<int> (i);
                    break;
                }
            }
        }
    }

    void MrInstrumentEngine::noteOff (int midiNote) noexcept
    {
        for (auto& v : voices)
        {
            if (v.active && v.key == midiNote && v.ampStage != EnvStage::release)
            {
                if (sustainPedal)
                    v.sustained = true;
                else
                {
                    v.ampStage = EnvStage::release;
                    v.fltStage = EnvStage::release;
                }
            }
        }
    }

    void MrInstrumentEngine::setSustainPedal (bool down) noexcept
    {
        if (sustainPedal == down)
            return;
        sustainPedal = down;
        if (! down)
        {
            for (auto& v : voices)
                if (v.active && v.sustained)
                {
                    v.sustained = false;
                    v.ampStage = EnvStage::release;
                    v.fltStage = EnvStage::release;
                }
        }
    }

    void MrInstrumentEngine::setPitchBendSemitones (float semitones) noexcept
    {
        pitchBendSemis = std::isfinite (semitones) ? std::clamp (semitones, -24.0f, 24.0f) : 0.0f;
    }

    void MrInstrumentEngine::setChannelPressure (float pressure) noexcept
    {
        channelPressure = std::isfinite (pressure) ? std::clamp (pressure, 0.0f, 1.0f) : 0.0f;
    }

    void MrInstrumentEngine::allNotesOff() noexcept
    {
        sustainPedal = false;
        for (auto& v : voices)
            if (v.active)
            {
                v.sustained = false;
                v.ampStage = EnvStage::release;
                v.fltStage = EnvStage::release;
            }
    }

    void MrInstrumentEngine::panic() noexcept
    {
        sustainPedal = false;
        lastPlayedKey = -1;
        for (auto& v : voices)
        {
            v.active = false;
            v.sustained = false;
            v.ampEnv = 0.0f;
            v.ampStage = EnvStage::off;
        }
        postFilter.reset();
        std::fill (echoBufL.begin(), echoBufL.end(), 0.0f);
        std::fill (echoBufR.begin(), echoBufR.end(), 0.0f);
        echoLpL = echoLpR = 0.0f;
        for (size_t i = 0; i < 4; ++i)
        {
            std::fill (revLines[i].begin(), revLines[i].end(), 0.0f);
            revLp[i] = 0.0f;
        }
        limEnv = 1.0f;
        sleeping = true;
        quietFrames = 0;
        currentActiveVoices.store (0, std::memory_order_relaxed);
    }

    float MrInstrumentEngine::sampleWavetable (float phase01, float morph01, float freqHz) const noexcept
    {
        const auto& bank = wavetableBank();
        const int mip = std::clamp (static_cast<int> (std::log2 (std::max (30.0f, freqHz) / 55.0f)), 0, WavetableBank::kMips - 1);
        const float mf = std::clamp (morph01, 0.0f, 1.0f) * static_cast<float> (WavetableBank::kFrames - 1);
        const int f0 = std::clamp (static_cast<int> (mf), 0, WavetableBank::kFrames - 2);
        const float fFrac = mf - static_cast<float> (f0);

        const float pos = (phase01 - std::floor (phase01)) * static_cast<float> (WavetableBank::kSize);
        const int i0 = static_cast<int> (pos) & (WavetableBank::kSize - 1);
        const int i1 = (i0 + 1) & (WavetableBank::kSize - 1);
        const float sFrac = pos - std::floor (pos);

        const float a = bank.data[f0][mip][i0] + sFrac * (bank.data[f0][mip][i1] - bank.data[f0][mip][i0]);
        const float b = bank.data[f0 + 1][mip][i0] + sFrac * (bank.data[f0 + 1][mip][i1] - bank.data[f0 + 1][mip][i0]);
        return a + fFrac * (b - a);
    }

    void MrInstrumentEngine::renderVoiceSample (Voice& v, float& outL, float& outR) noexcept
    {
        const float fs = static_cast<float> (sampleRate);
        const float dt = 1.0f / fs;
        v.age += dt;

        // Smooth pitch glide (skip exp() when already converged to target frequency)
        if (std::abs (v.targetFreqHz - v.freqHz) > 1.0e-3f)
        {
            const float glideRate = 1.0f - std::exp (-dt / std::max (0.004f, 0.004f + live.macros[3] * 0.14f));
            v.freqHz += (v.targetFreqHz - v.freqHz) * glideRate;
        }
        else
        {
            v.freqHz = v.targetFreqHz;
        }
        const float bendMult = (pitchBendSemis != 0.0f) ? std::pow (2.0f, pitchBendSemis / 12.0f) : 1.0f;
        const float freq = std::clamp (v.freqHz * bendMult, 18.0f, fs * 0.44f);
        const float inc = freq * dt;

        // Advance amplitude AHDSR
        const float aRate = dt / std::max (0.0005f, live.ampAttack);
        const float dRate = dt / std::max (0.005f, live.ampDecay);
        const float rRate = dt / std::max (0.005f, live.ampRelease);
        switch (v.ampStage)
        {
            case EnvStage::attack:
                v.ampEnv += aRate;
                if (v.ampEnv >= 1.0f)
                {
                    v.ampEnv = 1.0f;
                    v.ampStage = (v.holdTimer > 0.0f) ? EnvStage::hold : EnvStage::decay;
                }
                break;
            case EnvStage::hold:
                v.holdTimer -= dt;
                if (v.holdTimer <= 0.0f)
                    v.ampStage = EnvStage::decay;
                break;
            case EnvStage::decay:
                v.ampEnv -= (v.ampEnv - live.ampSustain) * std::min (1.0f, dRate * 4.5f);
                if (live.ampSustain <= 0.001f && v.ampEnv < 0.0004f)
                {
                    v.ampEnv = 0.0f;
                    v.active = false;
                    v.ampStage = EnvStage::off;
                    outL = outR = 0.0f;
                    return;
                }
                break;
            case EnvStage::sustain:
                v.ampEnv = live.ampSustain;
                break;
            case EnvStage::release:
                v.ampEnv -= v.ampEnv * std::min (1.0f, rRate * 5.0f) + 1.0e-5f;
                if (v.ampEnv <= 0.0002f)
                {
                    v.ampEnv = 0.0f;
                    v.active = false;
                    v.ampStage = EnvStage::off;
                    outL = outR = 0.0f;
                    return;
                }
                break;
            case EnvStage::off:
                v.active = false;
                outL = outR = 0.0f;
                return;
        }

        // Advance filter envelope
        if (v.fltStage == EnvStage::attack)
        {
            v.fltEnv += dt / std::max (0.0005f, live.fltAttack);
            if (v.fltEnv >= 1.0f) { v.fltEnv = 1.0f; v.fltStage = EnvStage::decay; }
        }
        else if (v.fltStage == EnvStage::decay)
        {
            v.fltEnv -= (v.fltEnv - live.fltSustain) * std::min (1.0f, (dt / std::max (0.005f, live.fltDecay)) * 4.5f);
        }
        else if (v.fltStage == EnvStage::release)
        {
            v.fltEnv *= std::max (0.0f, 1.0f - (dt / std::max (0.005f, live.fltRelease)) * 5.0f);
        }

        float sig = 0.0f;
        float sigR = 0.0f;
        bool stereo = false;

        switch (live.engine)
        {
            case EngineType::modeledStrings:
            {
                if (stringPool.size() < static_cast<size_t> (maxVoices * stringBufSize))
                    break;
                float* sbuf = stringPool.data() + static_cast<size_t> (v.voiceIndex) * static_cast<size_t> (stringBufSize);
                const int bufSz = stringBufSize;
                const float curLen = std::clamp (fs / std::max (24.0f, freq), 4.0f, static_cast<float> (bufSz - 4));
                const float readPos = static_cast<float> (v.stringPos) - curLen;
                const float wrapped = readPos < 0.0f ? readPos + static_cast<float> (bufSz) : readPos;
                const int i0 = static_cast<int> (wrapped) % bufSz;
                const int i1 = (i0 + 1) % bufSz;
                const float frac = wrapped - std::floor (wrapped);
                const float delayed = sbuf[static_cast<size_t> (i0)] + frac * (sbuf[static_cast<size_t> (i1)] - sbuf[static_cast<size_t> (i0)]);

                // Palm mute & damping
                const float muteAmt = (live.family == FamilyArchetype::pluckedVoices) ? live.macros[1] : live.macros[3];
                const float damp = std::clamp (0.14f + (1.0f - muteAmt) * 0.72f, 0.08f, 0.92f);
                const float decay = (v.ampStage == EnvStage::release) ? 0.965f : (0.9965f - muteAmt * 0.018f);
                v.stringLp = sanitize (v.stringLp + damp * (delayed - v.stringLp));
                sbuf[static_cast<size_t> (v.stringPos)] = sanitize (v.stringLp * decay);
                v.stringPos = (v.stringPos + 1) % bufSz;

                // Body resonance + bass sub/growl or guitar pickup
                sig = delayed;
                if (live.family == FamilyArchetype::bassGuitar)
                {
                    v.phase += inc;
                    if (v.phase >= 1.0f) v.phase -= 1.0f;
                    const float sub = std::sin (kTwoPi * v.phase) * live.macros[6] * 0.52f;
                    const float growl = std::tanh (sig * (1.2f + live.macros[5] * 2.5f)) * 0.85f;
                    sig = growl + sub;
                }
                else if (live.family == FamilyArchetype::electricGuitar)
                {
                    const float drive = 1.0f + live.macros[4] * 3.5f;
                    sig = std::tanh (sig * drive) / std::sqrt (drive);
                }
                else
                {
                    // Acoustic / plucked wooden body resonance
                    const float body = live.macros[1] * 0.35f;
                    v.bodyZ1 = sanitize (v.bodyZ1 * 0.96f + sig * 0.14f);
                    sig += v.bodyZ1 * body;
                }
                sig *= 1.35f;
                break;
            }

            case EngineType::subtractive:
            {
                if (live.family == FamilyArchetype::sub808)
                {
                    const float dropHz = freq * (live.macros[1] * 3.2f) * std::exp (-v.age * (18.0f + live.macros[0] * 28.0f));
                    v.phase += (freq + dropHz) * dt;
                    if (v.phase >= 1.0f) v.phase -= 1.0f;
                    const float pure = std::sin (kTwoPi * v.phase);
                    const float harm = std::sin (kTwoPi * 2.0f * v.phase) * live.macros[6] * 0.35f;
                    const float click = nextNoise (v.rng) * std::exp (-v.age * 280.0f) * live.macros[7] * 0.45f;
                    const float drv = 1.0f + live.macros[5] * 3.2f;
                    sig = std::tanh ((pure * (0.65f + 0.35f * live.macros[4]) + harm + click) * drv) * 0.82f;
                }
                else if (live.family == FamilyArchetype::organ)
                {
                    v.phase += inc;
                    if (v.phase >= 1.0f) v.phase -= 1.0f;
                    const float p = kTwoPi * v.phase;
                    sig = (live.macros[0] * std::sin (p * 0.5f)
                         + live.macros[1] * std::sin (p)
                         + live.macros[2] * std::sin (p * 2.0f)
                         + live.macros[3] * std::sin (p * 4.0f)) * 0.32f;
                    sig += nextNoise (v.rng) * std::exp (-v.age * 220.0f) * live.macros[4] * 0.25f;
                    const float rot = 1.0f + live.macros[6] * 0.22f * std::sin (kTwoPi * globalLfoPhase * 5.2f);
                    sig = std::tanh (sig * (1.0f + live.macros[7] * 2.0f)) * rot;
                }
                else if (live.family == FamilyArchetype::chipSynth)
                {
                    v.phase += inc;
                    if (v.phase >= 1.0f) v.phase -= 1.0f;
                    const float duty = std::clamp (0.12f + live.macros[0] * 0.76f, 0.12f, 0.88f);
                    float sq = (v.phase < duty ? 0.85f : -0.85f);
                    sq += polyBlep (v.phase, inc) - polyBlep (std::fmod (v.phase + 1.0f - duty, 1.0f), inc);
                    const float nz = nextNoise (v.rng) * live.macros[4] * 0.28f;
                    sig = (sq + nz) * 0.55f;
                    if (live.macros[5] > 0.05f)
                    {
                        const float steps = std::max (4.0f, 32.0f - live.macros[5] * 24.0f);
                        sig = std::round (sig * steps) / steps;
                    }
                }
                else
                {
                    // Lead / Pattern synth: band-limited PolyBLEP saw + optional unison detune
                    v.phase += inc;
                    if (v.phase >= 1.0f) v.phase -= 1.0f;
                    float saw1 = (2.0f * v.phase - 1.0f) - polyBlep (v.phase, inc);
                    const float shape = live.macros[0];
                    const float sq1 = (v.phase < 0.5f ? 1.0f : -1.0f) + polyBlep (v.phase, inc) - polyBlep (std::fmod (v.phase + 0.5f, 1.0f), inc);
                    float coreL = saw1 * shape + sq1 * (1.0f - shape);
                    float coreR = coreL;
                    const float uni = (live.family == FamilyArchetype::leadSynth) ? live.macros[4] : 0.25f;
                    if (uni > 0.05f)
                    {
                        const float det = 1.0f + 0.0085f * uni;
                        v.phase2 += inc * det;
                        if (v.phase2 >= 1.0f) v.phase2 -= 1.0f;
                        v.phase3 += inc / det;
                        if (v.phase3 >= 1.0f) v.phase3 -= 1.0f;
                        const float s2 = (2.0f * v.phase2 - 1.0f) - polyBlep (v.phase2, inc * det);
                        const float s3 = (2.0f * v.phase3 - 1.0f) - polyBlep (v.phase3, inc / det);
                        coreL = (coreL + s2 * uni * 0.7f) * 0.65f;
                        coreR = (coreR + s3 * uni * 0.7f) * 0.65f;
                        stereo = true;
                    }
                    sig = coreL * 0.58f;
                    sigR = coreR * 0.58f;
                }
                break;
            }

            case EngineType::fmAm:
            {
                v.phase += inc;
                if (v.phase >= 1.0f) v.phase -= 1.0f;
                float ratio = 2.0f;
                float index = 1.6f;
                if (live.family == FamilyArchetype::electricKeys)
                {
                    ratio = 1.0f + std::round (live.macros[1] * 6.0f);
                    index = (0.4f + live.macros[0] * 2.4f) * v.velocity * std::exp (-v.age * (2.2f + live.macros[1] * 3.0f));
                }
                else if (live.family == FamilyArchetype::malletsBells)
                {
                    ratio = 1.414f + live.macros[2] * 2.35f;
                    index = (0.8f + live.macros[0] * 3.2f) * std::exp (-v.age * (3.5f + (1.0f - live.macros[3]) * 5.0f));
                }
                else // bassSynth
                {
                    ratio = 0.5f + std::floor (live.macros[0] * 4.0f) * 0.5f;
                    index = (0.5f + live.macros[1] * 4.2f) * (0.4f + 0.6f * v.fltEnv);
                }

                // Prune modulator above Nyquist
                const float modHz = freq * ratio;
                float mod = 0.0f;
                if (modHz < fs * 0.44f)
                {
                    v.modPhase += modHz * dt;
                    if (v.modPhase >= 1.0f) v.modPhase -= 1.0f;
                    mod = std::sin (kTwoPi * v.modPhase) * index;
                }
                sig = std::sin (kTwoPi * v.phase + mod) * 0.68f;
                if (live.family == FamilyArchetype::bassSynth)
                {
                    sig += std::sin (kTwoPi * v.phase * 0.5f) * live.macros[4] * 0.45f;
                    sig = std::tanh (sig * (1.0f + live.macros[6] * 2.8f)) * 0.78f;
                }
                else if (live.family == FamilyArchetype::electricKeys)
                {
                    const float bark = 1.0f + live.macros[2] * 1.8f * v.velocity;
                    sig = std::tanh (sig * bark) * 0.85f;
                    const float trem = 1.0f - live.macros[3] * 0.35f * (0.5f + 0.5f * std::sin (kTwoPi * globalLfoPhase * 4.8f));
                    const float tremR = 1.0f - live.macros[3] * 0.35f * (0.5f - 0.5f * std::sin (kTwoPi * globalLfoPhase * 4.8f));
                    sigR = sig * tremR;
                    sig *= trem;
                    stereo = true;
                }
                break;
            }

            case EngineType::wavetable:
            {
                const float lfo = 0.5f + 0.5f * std::sin (kTwoPi * (globalLfoPhase * (0.35f + live.macros[2] * 1.4f)));
                const float basePos = (live.family == FamilyArchetype::atmospheres) ? live.macros[1] : live.macros[0];
                const float morph = std::clamp (basePos + (lfo - 0.5f) * live.macros[2] * 0.6f, 0.0f, 1.0f);
                const float drift = (live.family == FamilyArchetype::atmospheres) ? live.macros[4] : live.macros[3];
                const float det = 1.0f + drift * 0.0065f;
                v.phase += inc * det;
                if (v.phase >= 1.0f) v.phase -= 1.0f;
                v.phase2 += inc / det;
                if (v.phase2 >= 1.0f) v.phase2 -= 1.0f;

                // Optional phase warp
                const float warp = (live.family == FamilyArchetype::wavetable) ? live.macros[1] * 0.35f : 0.0f;
                const float pL = v.phase + warp * std::sin (kTwoPi * v.phase);
                const float pR = v.phase2 + warp * std::sin (kTwoPi * v.phase2);
                sig = sampleWavetable (pL, morph, freq) * 0.56f;
                sigR = sampleWavetable (pR, std::clamp (morph + 0.08f, 0.0f, 1.0f), freq) * 0.56f;

                // Shimmer octave or air texture
                if (live.family == FamilyArchetype::atmospheres && live.macros[6] > 0.1f && freq * 2.0f < fs * 0.44f)
                {
                    v.phase3 += inc * 2.0f;
                    if (v.phase3 >= 1.0f) v.phase3 -= 1.0f;
                    const float shim = std::sin (kTwoPi * v.phase3) * live.macros[6] * 0.18f;
                    sig += shim;
                    sigR -= shim * 0.8f;
                }
                const float air = (live.family == FamilyArchetype::atmospheres) ? live.macros[7] * 0.04f : live.macros[5] * 0.06f;
                if (air > 0.002f)
                {
                    sig += nextNoise (v.rng) * air;
                    sigR += nextNoise (v.rng) * air;
                }
                stereo = true;
                break;
            }

            case EngineType::percussion:
            {
                const int k = v.key;
                if (live.family == FamilyArchetype::drumKit)
                {
                    if (k == 35 || k == 36) // Kick
                    {
                        const float kf = 48.0f + 115.0f * std::exp (-v.age * 36.0f);
                        v.phase += kf * dt;
                        sig = std::tanh ((std::sin (kTwoPi * v.phase) * std::exp (-v.age * 7.5f)
                                         + nextNoise (v.rng) * std::exp (-v.age * 160.0f) * 0.35f) * 1.4f) * (0.4f + 0.8f * live.macros[0]);
                        if (v.age > 0.6f) v.active = false;
                    }
                    else if (k == 38 || k == 39 || k == 40 || k == 37) // Snare / Brush / Clap
                    {
                        v.phase += 185.0f * dt;
                        const float tone = std::sin (kTwoPi * v.phase) * std::exp (-v.age * 18.0f) * 0.55f;
                        const float nz = nextNoise (v.rng) * std::exp (-v.age * 11.0f) * 0.75f;
                        sig = (tone + nz) * (0.4f + 0.8f * live.macros[1]);
                        if (v.age > 0.45f) v.active = false;
                    }
                    else if (k == 42 || k == 44 || k == 46) // Hats
                    {
                        const float decay = (k == 46) ? 4.2f : 34.0f;
                        const float raw = nextNoise (v.rng);
                        const float hp = raw - v.stringLp;
                        v.stringLp = raw * 0.72f + v.stringLp * 0.28f;
                        sig = hp * std::exp (-v.age * decay) * (0.35f + 0.75f * live.macros[2]);
                        if (v.age > (k == 46 ? 0.85f : 0.18f)) v.active = false;
                    }
                    else // Toms / Cymbals / Perc
                    {
                        const float tf = 85.0f + static_cast<float> ((k % 12) * 18) + 65.0f * std::exp (-v.age * 22.0f);
                        v.phase += tf * dt;
                        sig = (std::sin (kTwoPi * v.phase) * std::exp (-v.age * 9.0f)
                              + nextNoise (v.rng) * std::exp (-v.age * 35.0f) * 0.25f) * (0.4f + 0.7f * live.macros[3]);
                        if (v.age > 0.55f) v.active = false;
                    }
                }
                else if (live.family == FamilyArchetype::loopSlicer)
                {
                    // Original synthesized break slice per key (C2..D#3)
                    const int slice = ((k - 36) % 16 + 16) % 16;
                    const float pitchMult = std::pow (2.0f, (live.macros[2] - 0.5f) * 1.0f);
                    const float gateLen = 0.08f + live.macros[3] * 0.35f;
                    const bool isKick = (slice % 4 == 0);
                    const bool isSnare = (slice % 4 == 2);
                    const float env = std::exp (-v.age / std::max (0.04f, gateLen * 0.45f));
                    if (isKick)
                    {
                        v.phase += (52.0f + 120.0f * std::exp (-v.age * 34.0f)) * pitchMult * dt;
                        sig = std::sin (kTwoPi * v.phase) * env;
                    }
                    else if (isSnare)
                    {
                        v.phase += 195.0f * pitchMult * dt;
                        sig = (std::sin (kTwoPi * v.phase) * 0.45f + nextNoise (v.rng) * 0.75f) * env;
                    }
                    else
                    {
                        const float n = nextNoise (v.rng);
                        const float hp = n - v.stringLp;
                        v.stringLp = n * 0.65f + v.stringLp * 0.35f;
                        sig = hp * env * 0.75f;
                    }
                    if (v.age > gateLen) v.active = false;
                }
                else // Percussion hits (P53 Mr Hitbox)
                {
                    const float tune = 110.0f + live.macros[1] * 260.0f;
                    v.phase += (tune + 90.0f * std::exp (-v.age * 40.0f)) * dt;
                    const float dec = 5.0f + (1.0f - live.macros[2]) * 24.0f;
                    sig = (std::sin (kTwoPi * v.phase) * live.macros[4] * 0.75f
                          + nextNoise (v.rng) * live.macros[3] * 0.65f) * std::exp (-v.age * dec);
                    sig = std::tanh (sig * (1.0f + live.macros[6] * 2.5f));
                    if (v.age > 0.6f) v.active = false;
                }
                break;
            }

            case EngineType::multisample:
            default:
            {
                // 1. Real shared immutable multisample zone playback if loaded
                if (v.zoneIndex >= 0 && activeZones != nullptr && v.zoneIndex < static_cast<int> (activeZones->size()))
                {
                    const auto& z = (*activeZones)[static_cast<size_t> (v.zoneIndex)];
                    const float ratio = static_cast<float> ((z.sampleRate / sampleRate) * std::pow (2.0, (v.key - z.rootKey + live.transposeSemitones) / 12.0));
                    const size_t idx0 = static_cast<size_t> (v.samplePos);
                    if (z.left != nullptr && idx0 + 1 < z.left->size())
                    {
                        const float frac = static_cast<float> (v.samplePos - static_cast<double> (idx0));
                        sig = ((*z.left)[idx0] + frac * ((*z.left)[idx0 + 1] - (*z.left)[idx0])) * z.gain;
                        if (z.right != nullptr && idx0 + 1 < z.right->size())
                        {
                            sigR = ((*z.right)[idx0] + frac * ((*z.right)[idx0 + 1] - (*z.right)[idx0])) * z.gain;
                            stereo = true;
                        }
                        v.samplePos += static_cast<double> (ratio * bendMult);
                        break;
                    }
                    v.active = false;
                    outL = outR = 0.0f;
                    return;
                }

                // 2. Built-in procedural acoustic harmonic synthesis (development fallback until cleared studio recordings are imported)
                const float vibRate = (live.family == FamilyArchetype::bowedStrings || live.family == FamilyArchetype::winds
                                       || live.family == FamilyArchetype::vocalEnsemble) ? 5.1f : 0.0f;
                const float vibDepth = (vibRate > 0.0f) ? (live.macros[3] * 0.009f * std::min (1.0f, v.age * 2.5f)) : 0.0f;
                const float vibMult = 1.0f + vibDepth * std::sin (kTwoPi * v.age * vibRate);
                v.phase += inc * vibMult;
                if (v.phase >= 1.0f) v.phase -= 1.0f;

                if (live.family == FamilyArchetype::concertPiano)
                {
                    // Felt / Grand / Upright harmonic partials with velocity-dependent brightness & hammer click
                    const float felt = live.macros[1];
                    const float hammer = (0.35f + 0.65f * v.velocity) * (0.5f + 0.5f * live.macros[0]);
                    const float p = kTwoPi * v.phase;
                    const float h2 = std::exp (-v.age * (1.8f + felt * 2.2f)) * (0.48f - felt * 0.24f) * hammer;
                    const float h3 = std::exp (-v.age * (3.2f + felt * 3.5f)) * (0.28f - felt * 0.16f) * hammer;
                    const float h4 = std::exp (-v.age * (5.0f + felt * 4.5f)) * (0.14f - felt * 0.09f) * hammer;
                    const float thump = nextNoise (v.rng) * std::exp (-v.age * 160.0f) * (0.06f + live.macros[5] * 0.14f);
                    sig = (std::sin (p) * 0.62f + std::sin (p * 2.0f) * h2 + std::sin (p * 3.0f) * h3 + std::sin (p * 4.0f) * h4 + thump) * 0.76f;
                }
                else if (live.family == FamilyArchetype::bowedStrings || live.family == FamilyArchetype::orchestralLayers)
                {
                    // Warm detuned ensemble saw pair
                    const float sec = live.macros[4];
                    const float det = 1.0f + 0.0045f * (0.3f + sec);
                    v.phase2 += inc * vibMult * det;
                    if (v.phase2 >= 1.0f) v.phase2 -= 1.0f;
                    const float s1 = (2.0f * v.phase - 1.0f) - polyBlep (v.phase, inc);
                    const float s2 = (2.0f * v.phase2 - 1.0f) - polyBlep (v.phase2, inc * det);
                    sig = (s1 * 0.55f + s2 * 0.45f) * 0.44f;
                    sigR = (s2 * 0.55f + s1 * 0.45f) * 0.44f;
                    stereo = true;
                }
                else if (live.family == FamilyArchetype::winds)
                {
                    const float p = kTwoPi * v.phase;
                    const float breath = nextNoise (v.rng) * (0.04f + live.macros[0] * 0.12f);
                    sig = (std::sin (p) * 0.68f + std::sin (p * 3.0f) * (0.14f + live.macros[1] * 0.18f) + breath) * 0.72f;
                }
                else if (live.family == FamilyArchetype::brass)
                {
                    const float p = kTwoPi * v.phase;
                    const float swell = 0.4f + 0.6f * v.fltEnv * v.velocity;
                    sig = (std::sin (p) * 0.55f + std::sin (p * 2.0f) * 0.32f * swell
                         + std::sin (p * 3.0f) * 0.20f * swell + std::sin (p * 4.0f) * 0.12f * swell) * 0.68f;
                }
                else // vocalEnsemble
                {
                    const float s1 = sampleWavetable (v.phase, 0.42f + live.macros[0] * 0.25f, freq);
                    v.phase2 += inc * vibMult * 1.0038f;
                    if (v.phase2 >= 1.0f) v.phase2 -= 1.0f;
                    const float s2 = sampleWavetable (v.phase2, 0.46f + live.macros[0] * 0.25f, freq);
                    sig = (s1 * 0.6f + s2 * 0.4f) * 0.58f;
                    sigR = (s2 * 0.6f + s1 * 0.4f) * 0.58f;
                    stereo = true;
                }
                break;
            }
        }

        // Per-voice low-pass SVF with filter envelope modulation (skipped for percussion)
        if (live.engine != EngineType::percussion)
        {
            const float envMod = std::pow (2.0f, live.voiceEnvAmount * v.fltEnv * 3.5f);
            const float fc = std::clamp (live.voiceCutoffHz * envMod * (0.55f + 0.45f * v.velocity), 60.0f, fs * 0.42f);
            const float g = std::tan (kPi * fc / fs);
            const float kv = 1.0f / (0.7071f + live.voiceResonance * 4.5f);
            const float a1v = 1.0f / (1.0f + g * (g + kv));
            const float a2v = g * a1v;
            const float a3v = g * a2v;
            const float x = stereo ? (0.5f * (sig + sigR)) : sig;
            const float v3 = x - v.svfIc2;
            const float v1 = a1v * v.svfIc1 + a2v * v3;
            const float v2 = v.svfIc2 + a2v * v.svfIc1 + a3v * v3;
            v.svfIc1 = sanitize (2.0f * v1 - v.svfIc1);
            v.svfIc2 = sanitize (2.0f * v2 - v.svfIc2);
            if (stereo)
            {
                const float side = (sig - sigR) * 0.5f;
                sig = v2 + side * 0.65f;
                sigR = v2 - side * 0.65f;
            }
            else
                sig = v2;
        }

        // Click-free voice steal crossfade
        if (v.stealRamp < 1.0f)
        {
            v.stealRamp = std::min (1.0f, v.stealRamp + dt / 0.004f);
            sig = sig * v.stealRamp + v.stealTail * (1.0f - v.stealRamp);
            if (stereo) sigR = sigR * v.stealRamp + v.stealTail * (1.0f - v.stealRamp);
        }

        const float gain = v.ampEnv * (0.28f + 0.72f * v.velocity);
        if (stereo)
        {
            outL = sanitize (sig * gain);
            outR = sanitize (sigR * gain);
        }
        else
        {
            outL = sanitize (sig * gain * v.panL);
            outR = sanitize (sig * gain * v.panR);
        }
    }

    void MrInstrumentEngine::processEcho (float& l, float& r) noexcept
    {
        if (! live.echoOn || live.echoMix <= 0.001f || echoBufL.empty())
            return;
        const int sz = static_cast<int> (echoBufL.size());
        const float baseSamps = std::clamp (live.echoTimeMs * 0.001f * static_cast<float> (sampleRate), 8.0f, static_cast<float> (sz - 4));
        const int dL = static_cast<int> (baseSamps);
        const int dR = (live.echoMode == 0) ? std::max (4, dL / 2)
                     : (live.echoMode == 1) ? std::clamp (static_cast<int> (baseSamps * 0.75f), 8, sz - 4)
                                            : dL;

        const int rL = (echoPos - dL + sz) % sz;
        const int rR = (echoPos - dR + sz) % sz;
        float tapL = echoBufL[static_cast<size_t> (rL)];
        float tapR = echoBufR[static_cast<size_t> (rR)];

        const float damp = std::clamp (1.0f - live.echoDamping * 0.75f, 0.12f, 0.98f);
        echoLpL = sanitize (echoLpL + damp * (tapL - echoLpL));
        echoLpR = sanitize (echoLpR + damp * (tapR - echoLpR));

        const float fb = std::clamp (live.echoFeedback, 0.0f, 0.88f);
        if (live.echoMode == 2) // ping-pong
        {
            echoBufL[static_cast<size_t> (echoPos)] = std::tanh (l + echoLpR * fb);
            echoBufR[static_cast<size_t> (echoPos)] = std::tanh (r + echoLpL * fb);
        }
        else if (live.echoMode == 0) // mono dual tap
        {
            const float m = 0.5f * (l + r);
            const float monoTap = 0.5f * (echoLpL + echoLpR);
            echoBufL[static_cast<size_t> (echoPos)] = std::tanh (m + monoTap * fb);
            echoBufR[static_cast<size_t> (echoPos)] = echoBufL[static_cast<size_t> (echoPos)];
        }
        else // stereo
        {
            echoBufL[static_cast<size_t> (echoPos)] = std::tanh (l + echoLpL * fb);
            echoBufR[static_cast<size_t> (echoPos)] = std::tanh (r + echoLpR * fb);
        }
        echoPos = (echoPos + 1) % sz;

        const float mix = live.echoMix;
        l = l * (1.0f - mix * 0.35f) + echoLpL * mix;
        r = r * (1.0f - mix * 0.35f) + echoLpR * mix;
    }

    void MrInstrumentEngine::processSpace (float& l, float& r) noexcept
    {
        if (! live.spaceOn || live.spaceMix <= 0.001f || revLines[0].empty())
            return;

        float x[4];
        for (size_t i = 0; i < 4; ++i)
        {
            const int len = std::max (16, static_cast<int> (static_cast<float> (revLines[i].size() - 4) * (0.45f + 0.55f * live.spaceSize)));
            const int idx = revPos[i] % len;
            x[i] = revLines[i][static_cast<size_t> (idx)];
        }

        // 4x4 Hadamard orthogonal mixing matrix (unitary: factor 0.5)
        const float h0 = 0.5f * (x[0] + x[1] + x[2] + x[3]);
        const float h1 = 0.5f * (x[0] - x[1] + x[2] - x[3]);
        const float h2 = 0.5f * (x[0] + x[1] - x[2] - x[3]);
        const float h3 = 0.5f * (x[0] - x[1] - x[2] + x[3]);
        const float mixed[4] { h0, h1, h2, h3 };

        const float fb = std::clamp (0.35f + live.spaceDecay * 0.58f, 0.2f, 0.94f);
        const float damp = std::clamp (1.0f - live.spaceDamping * 0.72f, 0.12f, 0.96f);
        const float in[4] { l * 0.5f, r * 0.5f, l * 0.5f, r * 0.5f };

        for (size_t i = 0; i < 4; ++i)
        {
            const int len = std::max (16, static_cast<int> (static_cast<float> (revLines[i].size() - 4) * (0.45f + 0.55f * live.spaceSize)));
            const int idx = revPos[i] % len;
            revLp[i] = sanitize (revLp[i] + damp * (mixed[i] - revLp[i]));
            revLines[i][static_cast<size_t> (idx)] = sanitize (in[i] + revLp[i] * fb);
            revPos[i] = (idx + 1) % len;
        }

        const float wetL = (x[0] + x[2]) * 0.55f;
        const float wetR = (x[1] + x[3]) * 0.55f;
        const float mix = live.spaceMix;
        l = l * (1.0f - mix * 0.35f) + wetL * mix;
        r = r * (1.0f - mix * 0.35f) + wetR * mix;
    }

    void MrInstrumentEngine::processDynamics (float& l, float& r) noexcept
    {
        if (live.dynamicsOn)
        {
            const float dryL = l, dryR = r;
            const float drive = 1.0f + live.dynamicsDrive * 5.0f;
            switch (live.dynamicsMode)
            {
                case 1: // limiter
                {
                    const float pk = std::max (std::abs (l), std::abs (r));
                    const float ceil = 0.89f;
                    const float target = (pk > ceil) ? (ceil / pk) : 1.0f;
                    limEnv = (target < limEnv) ? (limEnv * 0.7f + target * 0.3f) : (limEnv * 0.9992f + target * 0.0008f);
                    l *= limEnv;
                    r *= limEnv;
                    break;
                }
                case 2: // softSat
                    l = std::tanh (l * drive) / std::tanh (drive);
                    r = std::tanh (r * drive) / std::tanh (drive);
                    break;
                case 3: // hardSat
                {
                    const float g = 1.0f + live.dynamicsDrive * 4.0f;
                    l = std::clamp (l * g, -0.92f, 0.92f);
                    r = std::clamp (r * g, -0.92f, 0.92f);
                    break;
                }
                case 4: // distortion
                {
                    const float g = 1.5f + live.dynamicsDrive * 8.0f;
                    auto dist = [g] (float x) noexcept
                    {
                        const float y = x * g;
                        return std::tanh (y + 0.25f * y * y * (y >= 0.0f ? 1.0f : -1.0f)) * 0.85f;
                    };
                    l = dist (l);
                    r = dist (r);
                    break;
                }
                case 0: // patch-defined gentle saturation
                default:
                    l = std::tanh (l * (1.0f + live.dynamicsDrive * 1.6f));
                    r = std::tanh (r * (1.0f + live.dynamicsDrive * 1.6f));
                    break;
            }
            const float mix = live.dynamicsMix;
            l = dryL * (1.0f - mix) + l * mix;
            r = dryR * (1.0f - mix) + r * mix;
        }

        if (live.outputTrimDb != 0.0f)
        {
            const float trim = std::pow (10.0f, live.outputTrimDb / 20.0f);
            l *= trim;
            r *= trim;
        }
        l = std::clamp (sanitize (l), -4.0f, 4.0f);
        r = std::clamp (sanitize (r), -4.0f, 4.0f);
    }

    void MrInstrumentEngine::render (float* left, float* right, int numSamples) noexcept
    {
        pullPendingParams();
        if (left == nullptr || right == nullptr || numSamples <= 0)
            return;
        if (! live.active || live.missingDefinition || sleeping)
        {
            currentActiveVoices.store (0, std::memory_order_relaxed);
            return;
        }

        const bool writeTel = telemetryEnabled.load (std::memory_order_relaxed);
        float blockPeakL = 0.0f, blockPeakR = 0.0f;
        int scopeIdx = telScopeWrite.load (std::memory_order_relaxed);
        const float lfoInc = 1.0f / static_cast<float> (sampleRate);

        int maxActiveInBlock = 0;
        for (int i = 0; i < numSamples; ++i)
        {
            globalLfoPhase += lfoInc;
            if (globalLfoPhase >= 1.0f) globalLfoPhase -= 1.0f;

            float sumL = 0.0f, sumR = 0.0f;
            int activeNow = 0;
            for (auto& v : voices)
            {
                if (! v.active) continue;
                ++activeNow;
                float vL = 0.0f, vR = 0.0f;
                renderVoiceSample (v, vL, vR);
                sumL += vL;
                sumR += vR;
            }
            if (activeNow > maxActiveInBlock)
                maxActiveInBlock = activeNow;

            if (live.postFilterOn)
                postFilter.processSample (sumL, sumR);
            if (live.echoOn)
                processEcho (sumL, sumR);
            if (live.spaceOn)
                processSpace (sumL, sumR);
            processDynamics (sumL, sumR);

            left[i] += sumL;
            right[i] += sumR;

            const float aL = std::abs (sumL);
            const float aR = std::abs (sumR);
            if (aL > blockPeakL) blockPeakL = aL;
            if (aR > blockPeakR) blockPeakR = aR;

            if (activeNow == 0 && ! sustainPedal && aL < 1.0e-5f && aR < 1.0e-5f)
                ++quietFrames;
            else
                quietFrames = 0;

            if (writeTel)
            {
                telScopeL[static_cast<size_t> (scopeIdx)] = sumL;
                telScopeR[static_cast<size_t> (scopeIdx)] = sumR;
                scopeIdx = (scopeIdx + 1) & (scopeSamples - 1);
            }
        }

        currentActiveVoices.store (maxActiveInBlock, std::memory_order_relaxed);
        if (maxActiveInBlock == 0 && ! sustainPedal && quietFrames >= 1024)
            sleeping = true;

        if (writeTel)
        {
            telScopeWrite.store (scopeIdx, std::memory_order_relaxed);
            telPeakL.store (blockPeakL, std::memory_order_relaxed);
            telPeakR.store (blockPeakR, std::memory_order_relaxed);
        }
    }

    Telemetry MrInstrumentEngine::readTelemetry() const noexcept
    {
        Telemetry t;
        t.peakL = telPeakL.load (std::memory_order_relaxed);
        t.peakR = telPeakR.load (std::memory_order_relaxed);
        t.activeVoices = currentActiveVoices.load (std::memory_order_relaxed);
        t.totalSteals = totalSteals.load (std::memory_order_relaxed);
        t.sleeping = sleeping;
        const int start = telScopeWrite.load (std::memory_order_relaxed);
        for (int i = 0; i < scopeSamples; ++i)
        {
            const size_t idx = static_cast<size_t> ((start + i) & (scopeSamples - 1));
            t.scopeL[static_cast<size_t> (i)] = telScopeL[idx];
            t.scopeR[static_cast<size_t> (i)] = telScopeR[idx];
        }
        return t;
    }
}
