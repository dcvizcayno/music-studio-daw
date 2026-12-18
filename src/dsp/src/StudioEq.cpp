#include <ms/dsp/StudioEq.h>

#include "Biquad.h"
#include "LinearPhase.h"
#include "Glide.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <condition_variable>
#include <limits>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <thread>
#include <utility>

namespace ms::dsp::studioEq
{
    namespace
    {
        using detail::Biquad;

        constexpr std::array<float, bandCount> defaultFreq { 60.0f, 150.0f, 350.0f, 1000.0f, 3000.0f, 5000.0f, 10000.0f };
        constexpr std::array<float, bandCount> lowestFreq { 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 20.0f, 1000.0f };
        constexpr std::array<float, bandCount> highestFreq { 1000.0f, 20000.0f, 20000.0f, 20000.0f, 20000.0f, 20000.0f, 20000.0f };

        // Butterworth sections: one at Q 0.707 (12 dB per octave), or two (24 dB per octave).
        constexpr double butterworth2 = 0.70710678;
        constexpr std::array<double, 2> butterworth4 { 0.54119610, 1.30656296 };

        std::vector<ParamSpec> makeSpecs()
        {
            // Ids and names live for the life of the program, so the char pointers stay valid.
            static const std::array<const char*, bandCount> freqIds { "f1", "f2", "f3", "f4", "f5", "f6", "f7" };
            static const std::array<const char*, bandCount> gainIds { "g1", "g2", "g3", "g4", "g5", "g6", "g7" };
            static const std::array<const char*, bandCount> qIds { "", "q2", "q3", "q4", "q5", "q6", "" };
            static const std::array<const char*, bandCount> freqNames { "Low shelf", "Band 2", "Band 3", "Band 4", "Band 5", "Band 6", "High shelf" };
            static const std::array<const char*, bandCount> gainNames { "Low shelf gain", "Band 2 gain", "Band 3 gain", "Band 4 gain", "Band 5 gain", "Band 6 gain", "High shelf gain" };
            static const std::array<const char*, bandCount> qNames { "", "Band 2 Q", "Band 3 Q", "Band 4 Q", "Band 5 Q", "Band 6 Q", "" };

            std::vector<ParamSpec> s {
                ParamSpec { "lowCut",  "Low cut",  "Hz", cutOffLowHz, 1000.0f, cutOffLowHz, true },
                ParamSpec { "highCut", "High cut", "Hz", 1000.0f, cutOffHighHz, cutOffHighHz, true },
                ParamSpec { "steep",   "24 dB",    "",   0.0f, 1.0f, 0.0f, false, true },
                ParamSpec { "output",  "Output",   "dB", -18.0f, 18.0f, 0.0f } };
            for (size_t b = 0; b < bandCount; ++b)
            {
                s.push_back ({ freqIds[b], freqNames[b], "Hz", lowestFreq[b], highestFreq[b], defaultFreq[b], true });
                s.push_back ({ gainIds[b], gainNames[b], "dB", minGainDb, maxGainDb, 0.0f });
                if (! isShelf (static_cast<int> (b)))
                    s.push_back ({ qIds[b], qNames[b], "", minQ, maxQ, 1.0f, true });
            }
            s.push_back ({ "dynFreq",      "Dynamic band",      "Hz", 20.0f, 20000.0f, 3000.0f, true });
            s.push_back ({ "dynQ",         "Dynamic Q",         "",   minQ, maxQ, 2.0f, true });
            s.push_back ({ "dynThreshold", "Dynamic threshold", "dB", -60.0f, 0.0f, -24.0f });
            s.push_back ({ "dynRange",     "Dynamic range",     "dB", minGainDb, maxGainDb, 0.0f });
            s.push_back ({ "dynAttack",    "Dynamic attack",    "ms", 0.5f, 100.0f, 5.0f, true });
            s.push_back ({ "dynRelease",   "Dynamic release",   "ms", 10.0f, 1000.0f, 120.0f, true });

            // Eight free bands (ADR-0107). Ids and names are kept in a static list so their pointers stay valid.
            static const std::vector<std::string> text = []
            {
                std::vector<std::string> t;
                for (int b = 1; b <= freeBandCount; ++b)
                {
                    const auto n = std::to_string (b);
                    const std::pair<const char*, const char*> parts[] { { "Shape", " shape" }, { "Freq", "" }, { "Gain", " gain" },
                                                                        { "Q", " Q" }, { "Slope", " slope" }, { "Place", " listens to" } };
                    for (const auto& [id, name] : parts)
                    {
                        t.push_back ("b" + n + id);
                        t.push_back ("Free band " + n + name);
                    }
                }
                return t;
            }();
            constexpr std::array<float, freeBandCount> freeDefaults { 80.0f, 200.0f, 450.0f, 1000.0f, 2500.0f, 5000.0f, 9000.0f, 14000.0f };
            for (size_t b = 0; b < static_cast<size_t> (freeBandCount); ++b)
            {
                const auto* t = &text[b * 12];
                s.push_back ({ t[0].c_str(),  t[1].c_str(),  "",   0.0f, 6.0f, 0.0f, false, false, "Off|Bell|Low shelf|High shelf|Low cut|High cut|Notch" });
                s.push_back ({ t[2].c_str(),  t[3].c_str(),  "Hz", 20.0f, 20000.0f, freeDefaults[b], true });
                s.push_back ({ t[4].c_str(),  t[5].c_str(),  "dB", -24.0f, 24.0f, 0.0f });
                s.push_back ({ t[6].c_str(),  t[7].c_str(),  "",   minQ, 18.0f, 1.0f, true });
                s.push_back ({ t[8].c_str(),  t[9].c_str(),  "",   0.0f, 2.0f, 0.0f, false, false, "12 dB|24 dB|48 dB" });
                s.push_back ({ t[10].c_str(), t[11].c_str(), "",   0.0f, 2.0f, 0.0f, false, false, "Stereo|Mid|Side" });
            }
            s.push_back ({ "amount",     "Amount",              "%", 0.0f, 200.0f, 100.0f });
            s.push_back ({ "matchLevel", "Match level",         "",  0.0f, 1.0f, 0.0f, false, true });
            s.push_back ({ "hearChange", "Hear the change",     "",  0.0f, 1.0f, 0.0f, false, true });
            // When each free band works, then Linear phase (ADR-0108).
            static const std::vector<std::string> timing = []
            {
                std::vector<std::string> t;
                for (int b = 1; b <= freeBandCount; ++b)
                {
                    t.push_back ("b" + std::to_string (b) + "Timing");
                    t.push_back ("Free band " + std::to_string (b) + " works on");
                }
                return t;
            }();
            for (size_t b = 0; b < static_cast<size_t> (freeBandCount); ++b)
                s.push_back ({ timing[b * 2].c_str(), timing[b * 2 + 1].c_str(), "", 0.0f, 2.0f, 0.0f, false, false, "Always|Hits|Tails" });
            s.push_back ({ "linearPhase", "Linear phase", "", 0.0f, 1.0f, 0.0f, false, true });
            // F06 · Adaptive Resonance Control (ADR-0157): appended after linearPhase; inactive by default.
            s.push_back ({ "resEnabled",   "Adaptive resonance",    "",   0.0f, 1.0f, 0.0f, false, true });
            s.push_back ({ "resLowHz",     "Resonance low",         "Hz", 80.0f, 12000.0f, 500.0f, true });
            s.push_back ({ "resHighHz",    "Resonance high",        "Hz", 200.0f, 20000.0f, 10000.0f, true });
            s.push_back ({ "resSens",      "Resonance sensitivity", "%",  0.0f, 100.0f, 50.0f });
            s.push_back ({ "resMaxCut",    "Resonance cap",         "dB", 1.0f, 18.0f, 6.0f });
            s.push_back ({ "resAttack",    "Resonance attack",      "ms", 5.0f, 200.0f, 25.0f, true });
            s.push_back ({ "resRelease",   "Resonance release",     "ms", 20.0f, 600.0f, 140.0f, true });
            s.push_back ({ "resTransient", "Transient protect",     "%",  0.0f, 100.0f, 70.0f });
            s.push_back ({ "resListen",    "Resonance listen",      "",   0.0f, 1.0f, 0.0f, false, true });
            return s;
        }

        /** Zero-allocation, lock-free real-time STFT Adaptive Resonance suppressor (F06, ADR-0157).
            4x sqrt-Hann COLA (1024-pt FFT, 256-sample hop) with exact 1024-sample end-to-end latency.
            All buffers are fixed-size arrays: zero heap allocation and zero locks on the audio thread. */
        struct AdaptiveResonanceStage
        {
            static constexpr int N = resFftSize;
            static constexpr int H = resHopSize;
            static constexpr int bins = N / 2 + 1;

            void prepare (double sr) noexcept
            {
                sampleRate = sr > 1000.0 ? sr : 48000.0;
                for (int i = 0; i < N; ++i)
                {
                    const double hann = 0.5 * (1.0 - std::cos (2.0 * std::numbers::pi * static_cast<double> (i) / static_cast<double> (N)));
                    win[static_cast<size_t> (i)] = static_cast<float> (std::sqrt (std::max (0.0, hann)));
                }
                for (int p = 0; p < resCurvePoints; ++p)
                {
                    const double frac = static_cast<double> (p) / static_cast<double> (resCurvePoints - 1);
                    const double hz = 20.0 * std::pow (1000.0, frac);
                    curveBinMap[static_cast<size_t> (p)] = std::clamp (static_cast<int> (std::lround (hz * static_cast<double> (N) / sampleRate)), 1, bins - 1);
                }
                reset();
            }

            void reset() noexcept
            {
                for (auto& ch : inRing)   ch.fill (0.0f);
                for (auto& ch : outAccum) ch.fill (0.0f);
                for (auto& ch : dryDelay) ch.fill (0.0f);
                binCutDb.fill (0.0f);
                for (auto& c : liveCurveDb) c.store (0.0f, std::memory_order_relaxed);
                ringPos = 0;
                dryPos = 0;
                hopCount = 0;
                fastEnergy = 0.0f;
                slowEnergy = 0.0f;
                lastMaxCutDb = 0.0f;
            }

            void process (float* l, float* r, int count, const Settings& s) noexcept
            {
                for (int i = 0; i < count; ++i)
                {
                    const float inL = std::isfinite (l[i]) ? l[i] : 0.0f;
                    const float inR = std::isfinite (r[i]) ? r[i] : 0.0f;

                    const float dL = dryDelay[0][static_cast<size_t> (dryPos)];
                    const float dR = dryDelay[1][static_cast<size_t> (dryPos)];
                    dryDelay[0][static_cast<size_t> (dryPos)] = inL;
                    dryDelay[1][static_cast<size_t> (dryPos)] = inR;
                    dryPos = (dryPos + 1) % N;

                    inRing[0][static_cast<size_t> (ringPos)] = inL;
                    inRing[1][static_cast<size_t> (ringPos)] = inR;

                    // 4x sqrt-Hann sum of squares == 2.0 everywhere -> multiply by 0.5 for exact unity gain
                    const float wetL = outAccum[0][static_cast<size_t> (ringPos)] * 0.5f;
                    const float wetR = outAccum[1][static_cast<size_t> (ringPos)] * 0.5f;
                    outAccum[0][static_cast<size_t> (ringPos)] = 0.0f;
                    outAccum[1][static_cast<size_t> (ringPos)] = 0.0f;

                    ringPos = (ringPos + 1) % N;
                    if (++hopCount >= H)
                    {
                        hopCount = 0;
                        processHop (s);
                    }

                    if (s.resListen)
                    {
                        // Exact removed-signal audition: dryDelayed - wet
                        l[i] = dL - wetL;
                        r[i] = dR - wetR;
                    }
                    else
                    {
                        l[i] = wetL;
                        r[i] = wetR;
                    }
                }
            }

            int copyCurve (float* destDb, int count) const noexcept
            {
                const int n = std::min (count, resCurvePoints);
                for (int i = 0; i < n; ++i)
                    destDb[i] = liveCurveDb[static_cast<size_t> (i)].load (std::memory_order_relaxed);
                return n;
            }

            float currentMaxCutDb() const noexcept { return lastMaxCutDb; }

        private:
            static void fftInPlace (std::array<float, N>& re, std::array<float, N>& im, bool inverse) noexcept
            {
                // Bit-reversal permutation
                for (int i = 1, j = 0; i < N; ++i)
                {
                    int bit = N >> 1;
                    for (; j & bit; bit >>= 1)
                        j ^= bit;
                    j ^= bit;
                    if (i < j)
                    {
                        std::swap (re[static_cast<size_t> (i)], re[static_cast<size_t> (j)]);
                        std::swap (im[static_cast<size_t> (i)], im[static_cast<size_t> (j)]);
                    }
                }
                const double sign = inverse ? 1.0 : -1.0;
                for (int len = 2; len <= N; len <<= 1)
                {
                    const double ang = sign * 2.0 * std::numbers::pi / static_cast<double> (len);
                    const float wRe = static_cast<float> (std::cos (ang));
                    const float wIm = static_cast<float> (std::sin (ang));
                    const int half = len >> 1;
                    for (int i = 0; i < N; i += len)
                    {
                        float uRe = 1.0f, uIm = 0.0f;
                        for (int j = 0; j < half; ++j)
                        {
                            const size_t a = static_cast<size_t> (i + j);
                            const size_t b = static_cast<size_t> (i + j + half);
                            const float tRe = re[b] * uRe - im[b] * uIm;
                            const float tIm = re[b] * uIm + im[b] * uRe;
                            re[b] = re[a] - tRe;
                            im[b] = im[a] - tIm;
                            re[a] += tRe;
                            im[a] += tIm;
                            const float nextRe = uRe * wRe - uIm * wIm;
                            uIm = uRe * wIm + uIm * wRe;
                            uRe = nextRe;
                        }
                    }
                }
                if (inverse)
                {
                    const float invN = 1.0f / static_cast<float> (N);
                    for (int i = 0; i < N; ++i)
                    {
                        re[static_cast<size_t> (i)] *= invN;
                        im[static_cast<size_t> (i)] *= invN;
                    }
                }
            }

            void processHop (const Settings& s) noexcept
            {
                // Forward FFT both channels from inRing (oldest at ringPos, newest at ringPos-1)
                for (int ch = 0; ch < 2; ++ch)
                {
                    for (int i = 0; i < N; ++i)
                    {
                        const int idx = (ringPos + i) % N;
                        fftRe[ch][static_cast<size_t> (i)] = inRing[ch][static_cast<size_t> (idx)] * win[static_cast<size_t> (i)];
                        fftIm[ch][static_cast<size_t> (i)] = 0.0f;
                    }
                    fftInPlace (fftRe[ch], fftIm[ch], false);
                }

                // Stereo-linked power spectrum & broadband energy for transient protection
                double frameE = 0.0;
                for (int k = 0; k < bins; ++k)
                {
                    const size_t uk = static_cast<size_t> (k);
                    const float pL = fftRe[0][uk] * fftRe[0][uk] + fftIm[0][uk] * fftIm[0][uk];
                    const float pR = fftRe[1][uk] * fftRe[1][uk] + fftIm[1][uk] * fftIm[1][uk];
                    const float p = 0.5f * (pL + pR);
                    powerDb[uk] = static_cast<float> (10.0 * std::log10 (static_cast<double> (p) + 1.0e-12));
                    if (k >= 1)
                        frameE += static_cast<double> (p);
                }

                const double hopSec = static_cast<double> (H) / sampleRate;
                const float sAtk = static_cast<float> (1.0 - std::exp (-hopSec / 0.085));
                const float curE = static_cast<float> (frameE);
                const float fluxDb = static_cast<float> (10.0 * std::log10 ((static_cast<double> (curE) + 1.0e-10)
                                                                          / (static_cast<double> (slowEnergy) + 1.0e-10)));
                slowEnergy += (curE - slowEnergy) * sAtk;
                const float transWeight = std::clamp ((fluxDb - 1.8f) / 5.5f, 0.0f, 1.0f);
                const float protAmt = std::clamp (s.resTransientProtect / 100.0f, 0.0f, 1.0f);
                const float protScale = 1.0f - protAmt * transWeight;

                const float loHz = std::min (s.resLowHz, s.resHighHz);
                const float hiHz = std::max (s.resLowHz, s.resHighHz);
                const int lowBin  = std::clamp (static_cast<int> (std::floor (static_cast<double> (loHz) * N / sampleRate)), 3, bins - 2);
                const int highBin = std::clamp (static_cast<int> (std::ceil  (static_cast<double> (hiHz) * N / sampleRate)), lowBin, bins - 2);

                const float sens = std::clamp (s.resSens / 100.0f, 0.0f, 1.0f);
                const float maxCut = std::clamp (s.resMaxCutDb, 1.0f, 18.0f);
                // Prominent narrow peaks stand out > threshDb above surrounding +/-3..10 bin baseline
                const float threshDb = 16.5f - sens * 11.0f; // sens 0%->16.5 dB, 50%->11 dB, 100%->5.5 dB

                const float atkCoeff = static_cast<float> (std::exp (-hopSec / std::max (0.004, static_cast<double> (s.resAttackMs) * 0.001)));
                const float relCoeff = static_cast<float> (std::exp (-hopSec / std::max (0.015, static_cast<double> (s.resReleaseMs) * 0.001)));

                float maxActiveCut = 0.0f;

                for (int k = 0; k < bins; ++k)
                {
                    const size_t uk = static_cast<size_t> (k);
                    float targetCutDb = 0.0f;

                    if (k >= lowBin && k <= highBin && powerDb[uk] > -42.0f)
                    {
                        // Local spectral baseline from surrounding bins [k-10..k-3] U [k+3..k+10]
                        float sumDb = 0.0f;
                        int cnt = 0;
                        for (int d = -10; d <= 10; ++d)
                        {
                            if (std::abs (d) < 3)
                                continue;
                            const int j = k + d;
                            if (j >= 1 && j < bins)
                            {
                                sumDb += powerDb[static_cast<size_t> (j)];
                                ++cnt;
                            }
                        }
                        const float baseDb = cnt > 0 ? (sumDb / static_cast<float> (cnt)) : powerDb[uk];
                        const float excess = powerDb[uk] - baseDb;
                        if (excess > threshDb)
                        {
                            const float desired = (excess - threshDb) * (0.65f + 0.55f * sens) * protScale;
                            targetCutDb = -std::min (maxCut, std::max (0.0f, desired));
                        }
                    }

                    // Asymmetric attack (cutting deeper) vs release (returning to 0 dB)
                    const float prev = binCutDb[uk];
                    const float coeff = (targetCutDb < prev) ? atkCoeff : relCoeff;
                    const float smoothed = std::clamp (coeff * prev + (1.0f - coeff) * targetCutDb, -maxCut, 0.0f);
                    binCutDb[uk] = smoothed;
                    maxActiveCut = std::min (maxActiveCut, smoothed);
                }

                lastMaxCutDb = maxActiveCut;

                // Publish lock-free 64-point curve for StudioEqView
                for (int p = 0; p < resCurvePoints; ++p)
                    liveCurveDb[static_cast<size_t> (p)].store (binCutDb[static_cast<size_t> (curveBinMap[static_cast<size_t> (p)])],
                                                                std::memory_order_relaxed);

                // Smooth gain across 3 bins (0.25, 0.50, 0.25) and enforce strict reduction cap
                const float minLinGain = std::pow (10.0f, -maxCut / 20.0f);
                for (int k = 0; k < bins; ++k)
                {
                    const int km = std::max (0, k - 1);
                    const int kp = std::min (bins - 1, k + 1);
                    const float cutDb = 0.25f * binCutDb[static_cast<size_t> (km)]
                                      + 0.50f * binCutDb[static_cast<size_t> (k)]
                                      + 0.25f * binCutDb[static_cast<size_t> (kp)];
                    binGain[static_cast<size_t> (k)] = std::clamp (std::pow (10.0f, cutDb / 20.0f), minLinGain, 1.0f);
                }

                // Apply gain and overlap-add back into outAccum
                for (int ch = 0; ch < 2; ++ch)
                {
                    for (int k = 0; k < bins; ++k)
                    {
                        const size_t uk = static_cast<size_t> (k);
                        const float g = binGain[uk];
                        fftRe[ch][uk] *= g;
                        fftIm[ch][uk] *= g;
                        if (k > 0 && k < N / 2)
                        {
                            const size_t mirror = static_cast<size_t> (N - k);
                            fftRe[ch][mirror] =  fftRe[ch][uk];
                            fftIm[ch][mirror] = -fftIm[ch][uk];
                        }
                    }
                    fftInPlace (fftRe[ch], fftIm[ch], true);
                    for (int i = 0; i < N; ++i)
                    {
                        const int idx = (ringPos + i) % N;
                        outAccum[ch][static_cast<size_t> (idx)] += fftRe[ch][static_cast<size_t> (i)] * win[static_cast<size_t> (i)];
                    }
                }
            }

            double sampleRate = 48000.0;
            std::array<float, N> win {};
            std::array<std::array<float, N>, 2> inRing {};
            std::array<std::array<float, N>, 2> outAccum {};
            std::array<std::array<float, N>, 2> dryDelay {};
            std::array<std::array<float, N>, 2> fftRe {};
            std::array<std::array<float, N>, 2> fftIm {};
            std::array<float, bins> powerDb {};
            std::array<float, bins> binCutDb {};
            std::array<float, bins> binGain {};
            std::array<int, resCurvePoints> curveBinMap {};
            std::array<std::atomic<float>, resCurvePoints> liveCurveDb {};
            int ringPos = 0, dryPos = 0, hopCount = 0;
            float fastEnergy = 0.0f, slowEnergy = 0.0f, lastMaxCutDb = 0.0f;
        };

        /** The filters one channel runs, designed from the settings. */
        struct Design
        {
            std::array<Biquad, 2> lowCut {}, highCut {};
            int cutSections = 1;
            bool useLowCut = false, useHighCut = false;
            std::array<Biquad, bandCount> bands {};
            std::array<bool, bandCount> bandOn {};
            Biquad dynamic {};
            bool dynamicOn = false;
            float output = 1.0f;
            struct Free
            {
                std::array<Biquad, 4> f {};
                int sections = 0;          // 0 = off
                Place place = Place::stereo;
                Timing timing = Timing::always;
                /** Stereo and always on: part of the linear-phase filter when that is on. */
                [[nodiscard]] bool fixed() const noexcept { return place == Place::stereo && timing == Timing::always; }
            };
            std::array<Free, freeBandCount> free {};
            bool anyFree = false, anyMidSide = false, anyTimed = false;
        };

        // Butterworth eighth order (48 dB per octave): four sections.
        constexpr std::array<double, 4> butterworth8 { 0.50979558, 0.60134489, 0.89997622, 2.56291545 };

        /** One free band's filters (gain already scaled by Amount). */
        void designFree (const Settings::FreeBand& b, float amount, double sr, Design::Free& out) noexcept
        {
            out.place = b.place;
            out.timing = b.timing;
            out.sections = 0;
            if (! b.active())
                return;
            const auto f = std::clamp (static_cast<double> (b.freq), 10.0, sr * 0.45);
            const auto gain = static_cast<double> (b.gain * amount);
            const auto q = std::clamp (static_cast<double> (b.q), 0.1, 18.0);
            switch (b.shape)
            {
                case Shape::bell:      out.f[0].peak (sr, f, q, gain); out.sections = 1; break;
                case Shape::lowShelf:  out.f[0].lowShelf (sr, f, gain); out.sections = 1; break;
                case Shape::highShelf: out.f[0].highShelf (sr, f, gain); out.sections = 1; break;
                case Shape::notch:     out.f[0].notch (sr, f, q); out.sections = 1; break;
                case Shape::lowCut:
                case Shape::highCut:
                {
                    const auto slope = std::clamp (b.slope, 0, 2);
                    out.sections = slope == 0 ? 1 : slope == 1 ? 2 : 4;
                    for (int k = 0; k < out.sections; ++k)
                    {
                        const auto sq = slope == 0 ? butterworth2 : slope == 1 ? butterworth4[static_cast<size_t> (k)] : butterworth8[static_cast<size_t> (k)];
                        if (b.shape == Shape::lowCut) out.f[static_cast<size_t> (k)].highPass (sr, f, sq);
                        else                          out.f[static_cast<size_t> (k)].lowPass (sr, f, sq);
                    }
                    break;
                }
                case Shape::off: break;
            }
        }

        void design (const Settings& s, double sr, Design& d, float dynamicGainDb = 0.0f) noexcept
        {
            const auto nyquistSafe = sr * 0.45;
            auto clampF = [nyquistSafe] (double f) { return std::clamp (f, 10.0, nyquistSafe); };
            d.cutSections = s.steep ? 2 : 1;
            d.useLowCut = s.lowCutOn();
            d.useHighCut = s.highCutOn() && s.highCut < nyquistSafe;
            for (int k = 0; k < d.cutSections; ++k)
            {
                const auto q = s.steep ? butterworth4[static_cast<size_t> (k)] : butterworth2;
                if (d.useLowCut) d.lowCut[static_cast<size_t> (k)].highPass (sr, clampF (s.lowCut), q);
                if (d.useHighCut) d.highCut[static_cast<size_t> (k)].lowPass (sr, clampF (s.highCut), q);
            }
            for (int b = 0; b < bandCount; ++b)
            {
                const auto i = static_cast<size_t> (b);
                d.bandOn[i] = std::abs (s.gain[i]) > 0.01f;
                if (! d.bandOn[i])
                    continue;
                const auto f = clampF (s.freq[i]);
                const auto g = s.gain[i] * s.amount;
                if (b == 0)                  d.bands[i].lowShelf (sr, f, g);
                else if (b == bandCount - 1) d.bands[i].highShelf (sr, f, g);
                else                         d.bands[i].peak (sr, f, std::clamp (s.q[i], minQ, maxQ), g);
            }
            d.anyFree = d.anyMidSide = false;
            for (size_t b = 0; b < static_cast<size_t> (freeBandCount); ++b)
            {
                designFree (s.free[b], s.amount, sr, d.free[b]);
                d.anyFree = d.anyFree || d.free[b].sections > 0;
                d.anyMidSide = d.anyMidSide || (d.free[b].sections > 0 && d.free[b].place != Place::stereo);
                d.anyTimed = d.anyTimed || (d.free[b].sections > 0 && d.free[b].timing != Timing::always);
            }
            d.dynamicOn = std::abs (dynamicGainDb * s.amount) > 0.01f;
            if (d.dynamicOn)
                d.dynamic.peak (sr, clampF (s.dynFreq), std::clamp (s.dynQ, minQ, maxQ), dynamicGainDb * s.amount);
            d.output = std::pow (10.0f, s.outputDb / 20.0f);
        }

        double magnitude (const Biquad& f, double w) noexcept
        {
            const std::complex<double> z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
            const auto num = f.b0 + f.b1 * z1 + f.b2 * z2;
            const auto den = 1.0 + f.a1 * z1 + f.a2 * z2;
            return std::abs (num / den);
        }

        double fixedResponseAt (const Design& d, double sr, double hz) noexcept
        {
            const auto w = 2.0 * std::numbers::pi * std::min (hz, sr * 0.5) / sr;
            double g = 1.0;
            for (int k = 0; k < d.cutSections; ++k)
            {
                if (d.useLowCut)  g *= magnitude (d.lowCut[static_cast<size_t> (k)], w);
                if (d.useHighCut) g *= magnitude (d.highCut[static_cast<size_t> (k)], w);
            }
            for (size_t b = 0; b < static_cast<size_t> (bandCount); ++b)
                if (d.bandOn[b])
                    g *= magnitude (d.bands[b], w);
            for (const auto& fb : d.free)
                if (fb.sections > 0 && fb.fixed())
                    for (int k = 0; k < fb.sections; ++k)
                        g *= magnitude (fb.f[static_cast<size_t> (k)], w);
            return g;
        }

        using FirType = detail::LinearPhaseFir<linearPhaseTaps, linearPhaseBlock>;

        /** Lock-free audio-to-worker handshake for off-audio-thread linear-phase FIR re-designs (ADR-0127). */
        struct AsyncFirJob
        {
            enum State : int { idle = 0, requested = 1, working = 2, ready = 3 };
            std::atomic<int> state { idle };
            Settings settings {};
            double sr = 48000.0;
            std::vector<float> result;
        };

        /** Single shared background thread that designs linear-phase FIR partitions off the audio thread.
            Sleeps indefinitely on a condition variable when no StudioEqEffect is registered; audio thread
            never acquires a lock or performs a syscall (only atomic acquire/release on its own job). */
        class FirWorker
        {
        public:
            static FirWorker& instance()
            {
                static FirWorker worker;
                return worker;
            }

            void registerJob (const std::shared_ptr<AsyncFirJob>& job)
            {
                if (job == nullptr)
                    return;
                {
                    const std::lock_guard lock (mutex);
                    jobs.push_back (job);
                    if (! thread.joinable())
                        thread = std::thread ([this] { run(); });
                }
                cv.notify_one();
            }

            void unregisterJob (const std::shared_ptr<AsyncFirJob>& job)
            {
                if (job == nullptr)
                    return;
                const std::lock_guard lock (mutex);
                jobs.erase (std::remove (jobs.begin(), jobs.end(), job), jobs.end());
            }

            void notifyPending() noexcept { pending.store (true, std::memory_order_release); }

        private:
            FirWorker() = default;
            ~FirWorker()
            {
                {
                    const std::lock_guard lock (mutex);
                    stop = true;
                }
                cv.notify_all();
                if (thread.joinable())
                    thread.join();
            }

            void run()
            {
                std::vector<float> designScratch (static_cast<size_t> (2 * linearPhaseTaps), 0.0f);
                std::vector<float> frameScratch (static_cast<size_t> (2 * FirType::fftSize), 0.0f);
                std::vector<std::shared_ptr<AsyncFirJob>> snapshot;

                for (;;)
                {
                    {
                        std::unique_lock lock (mutex);
                        if (stop)
                            return;
                        if (jobs.empty())
                        {
                            cv.wait (lock, [this] { return stop || ! jobs.empty(); });
                            if (stop)
                                return;
                        }
                        else if (! pending.load (std::memory_order_acquire))
                        {
                            cv.wait_for (lock, std::chrono::milliseconds (2), [this] { return stop; });
                            if (stop)
                                return;
                        }
                        if (! pending.exchange (false, std::memory_order_acq_rel))
                            continue;
                        snapshot = jobs;
                    }

                    for (const auto& job : snapshot)
                    {
                        if (job->state.load (std::memory_order_acquire) != AsyncFirJob::requested)
                            continue;
                        job->state.store (AsyncFirJob::working, std::memory_order_relaxed);
                        Design d;
                        design (job->settings, job->sr, d);
                        const auto sr = job->sr;
                        FirType::computePartitions ([&d, sr] (double hz) { return fixedResponseAt (d, sr, hz); },
                                                    sr, job->result, designScratch, frameScratch);
                        job->state.store (AsyncFirJob::ready, std::memory_order_release);
                    }
                    snapshot.clear();
                }
            }

            std::mutex mutex;
            std::condition_variable cv;
            std::vector<std::shared_ptr<AsyncFirJob>> jobs;
            std::atomic<bool> pending { false };
            bool stop = false;
            std::thread thread;
        };

        class StudioEqEffect final : public Effect
        {
        public:
            StudioEqEffect() : Effect (EffectType::studioEq) { cached.assign (specs().size(), -1.0e9f); }
            ~StudioEqEffect() override { FirWorker::instance().unregisterJob (asyncJob); }

            void prepare (double sr, int) override
            {
                sampleRate = sr;
                if (! fir.allocated())
                    fir.allocate();   // about 0.4 MB; here, never on the audio thread
                fir.clearDesign();
                FirWorker::instance().unregisterJob (asyncJob);
                asyncJob = std::make_shared<AsyncFirJob>();
                asyncJob->result.assign (FirType::partitionStorageSize, 0.0f);
                FirWorker::instance().registerJob (asyncJob);
                for (auto& line : dryLine)
                    line.assign (static_cast<size_t> (linearPhaseLatency), 0.0f);
                wasLinear = false;
                std::fill (cached.begin(), cached.end(), -1.0e9f);
                settings.dynFreq = -1.0f;   // the next update designs the detector at this rate
                outputGlide.prepare (sr);
                resStage.prepare (sr);
                wasResEnabled = false;
                reset();
            }
            void reset() noexcept override
            {
                for (auto& d : channels)
                {
                    for (auto& f : d.lowCut) f.clear();
                    for (auto& f : d.highCut) f.clear();
                    for (auto& f : d.bands) f.clear();
                    for (auto& fb : d.free) for (auto& f : fb.f) f.clear();
                    d.dynamic.clear();
                }
                detector.clear();
                envelope = 0.0f;
                fastEnv = slowEnv = hitSmooth = 0.0f;
                hitWeight.fill (0.0f);
                fir.reset();
                for (auto& line : dryLine) std::fill (line.begin(), line.end(), 0.0f);
                dryPos = 0;
                outputGlide.reset();
                resStage.reset();
                livePeakL.store (0.0f, std::memory_order_relaxed);
                livePeakR.store (0.0f, std::memory_order_relaxed);
                liveDynGainDb.store (0.0f, std::memory_order_relaxed);
                liveHitWeight.store (0.0f, std::memory_order_relaxed);
                liveResMaxCutDb.store (0.0f, std::memory_order_relaxed);
                liveActive.store (false, std::memory_order_relaxed);
            }

            int latencySamples() const noexcept override
            {
                const int lp  = param (linearPhaseIndex) >= 0.5f ? linearPhaseLatency : 0;
                const int res = param (resEnabledIndex)  >= 0.5f ? resLatency : 0;
                return lp + res;
            }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                updateDesign();
                for (int start = 0; start < n; start += chunk)
                    processChunk (l + start, r + start, std::min (chunk, n - start));
                const float resCut = settings.resEnabled ? resStage.currentMaxCutDb() : 0.0f;
                const float gr = settings.resEnabled ? std::min (dynamicGain, resCut) : dynamicGain;
                reduction.store (gr, std::memory_order_relaxed);

                // Lock-free read-only post-output peak & telemetry capture (never alters audio samples)
                float pkL = 0.0f;
                float pkR = 0.0f;
                for (int i = 0; i < n; ++i)
                {
                    pkL = std::max (pkL, std::fabs (l[i]));
                    pkR = std::max (pkR, std::fabs (r[i]));
                }
                auto atomicMaxStore = [] (std::atomic<float>& slot, float v) noexcept
                {
                    float cur = slot.load (std::memory_order_relaxed);
                    while (v > cur && ! slot.compare_exchange_weak (cur, v, std::memory_order_relaxed, std::memory_order_relaxed))
                    {
                    }
                };
                atomicMaxStore (livePeakL, pkL);
                atomicMaxStore (livePeakR, pkR);
                liveDynGainDb.store (dynamicGain, std::memory_order_relaxed);
                liveHitWeight.store (hitSmooth, std::memory_order_relaxed);
                liveResMaxCutDb.store (resCut, std::memory_order_relaxed);
                liveActive.store (true, std::memory_order_release);
            }

        private:
            static constexpr int chunk = 256;

            void processChunk (float* l, float* r, int n) noexcept
            {
                {
                    // Watch mode: keep what comes in (before any band) for the EQ window's spectrum.
                    auto pos = inputWrite.load (std::memory_order_relaxed);
                    for (int i = 0; i < n; ++i)
                        input[static_cast<size_t> ((pos + i) % inputHistory)].store (0.5f * (l[i] + r[i]), std::memory_order_relaxed);
                    pos = (pos + n) % inputHistory;
                    inputWrite.store (pos, std::memory_order_release);
                    inputFilled.store (std::min (inputHistory, inputFilled.load (std::memory_order_relaxed) + n), std::memory_order_relaxed);
                }
                // Linear phase (ADR-0108): the fixed bands run as one linear-phase filter first, and the
                // dry signal for Hear the change waits as long as that filter does.
                const bool linear = settings.linearPhase && fir.allocated();
                if (linear)
                {
                    // Install any completed off-audio-thread FIR design (fast copy + 1-block crossfade).
                    if (asyncJob != nullptr && asyncJob->state.load (std::memory_order_acquire) == AsyncFirJob::ready)
                    {
                        fir.installPartitions (asyncJob->result);
                        asyncJob->state.store (AsyncFirJob::idle, std::memory_order_release);
                    }
                    if (firDirty && samplesSinceFir >= static_cast<int> (sampleRate * 0.03))
                    {
                        if (! fir.hasDesign() || asyncJob == nullptr)
                        {
                            // First cold design runs synchronously so offline renders/tests start exact.
                            designFir();
                        }
                        else if (asyncJob->state.load (std::memory_order_acquire) == AsyncFirJob::idle)
                        {
                            asyncJob->settings = settings;
                            asyncJob->sr = sampleRate;
                            firDirty = false;
                            samplesSinceFir = 0;
                            asyncJob->state.store (AsyncFirJob::requested, std::memory_order_release);
                            FirWorker::instance().notifyPending();
                        }
                    }
                    samplesSinceFir += n;
                    for (int i = 0; i < n; ++i)
                    {
                        const auto k = static_cast<size_t> (dryPos);
                        delayedDry[0][static_cast<size_t> (i)] = dryLine[0][k];
                        delayedDry[1][static_cast<size_t> (i)] = dryLine[1][k];
                        dryLine[0][k] = l[i];
                        dryLine[1][k] = r[i];
                        dryPos = (dryPos + 1) % linearPhaseLatency;
                    }
                    fir.process (l, r, n);
                }
                float* io[2] = { l, r };
                // The dynamic band works in 32-sample steps: the detector follows the level of its
                // own range on the left and right mix, then the bell's gain is set for the step.
                for (int start = 0; start < n; start += 32)
                {
                    const auto count = std::min (32, n - start);
                    if (settings.dynamicOn())
                        followDynamic (l + start, r + start, count);
                    else if (dynamicGain != 0.0f)
                        setDynamicGain (0.0f);
                    const bool delta = settings.hearChange;
                    if (delta)
                    {
                        const auto* fromL = linear ? delayedDry[0].data() + start : l + start;
                        const auto* fromR = linear ? delayedDry[1].data() + start : r + start;
                        std::copy (fromL, fromL + count, dry[0].begin());
                        std::copy (fromR, fromR + count, dry[1].begin());
                    }
                    if (channels[0].anyTimed)
                        followHits (l + start, r + start, count);
                    for (size_t c = 0; c < 2; ++c)
                    {
                        auto& d = channels[c];
                        auto* x = io[c] + start;
                        for (int i = 0; i < count; ++i)
                        {
                            float s = std::isfinite (x[i]) ? x[i] : 0.0f;
                            if (linear)
                            {
                                x[i] = d.dynamicOn ? d.dynamic.run (s) : s;
                                continue;
                            }
                            if (d.useLowCut)
                                for (int k = 0; k < d.cutSections; ++k)
                                    s = d.lowCut[static_cast<size_t> (k)].run (s);
                            for (size_t b = 0; b < static_cast<size_t> (bandCount); ++b)
                                if (d.bandOn[b])
                                    s = d.bands[b].run (s);
                            if (d.dynamicOn)
                                s = d.dynamic.run (s);
                            if (d.useHighCut)
                                for (int k = 0; k < d.cutSections; ++k)
                                    s = d.highCut[static_cast<size_t> (k)].run (s);
                            x[i] = s;
                        }
                    }
                    if (channels[0].anyFree)
                        runFree (l + start, r + start, count, linear);
                    const auto gainTarget = channels[0].output * matchGain;
                    for (int i = 0; i < count; ++i)
                    {
                        const auto k = static_cast<size_t> (i);
                        const auto gain = outputGlide.next (gainTarget);   // glides while hearing the change too
                        if (delta)
                        {
                            l[start + i] -= dry[0][k];
                            r[start + i] -= dry[1][k];
                        }
                        else
                        {
                            l[start + i] *= gain;
                            r[start + i] *= gain;
                        }
                    }
                }
                // F06 · Adaptive Resonance Control (ADR-0157): runs post-EQ when enabled (adds exact resLatency = 1024 smp).
                if (settings.resEnabled)
                    resStage.process (l, r, n, settings);
            }

            /** The free bands: stereo ones on each side, then mid and side ones on the middle and the
                difference. Linear filters in a row give the same result in any order, so the order of
                the bands does not matter. Each band keeps two filter states (left and right, or one used). */
            void runFree (float* l, float* r, int count, bool linear) noexcept
            {
                auto& d0 = channels[0];
                auto& d1 = channels[1];
                for (int i = 0; i < count; ++i)
                {
                    float a = l[i], b = r[i];
                    for (size_t n = 0; n < static_cast<size_t> (freeBandCount); ++n)
                    {
                        auto& f0 = d0.free[n];
                        if (f0.sections == 0 || f0.place != Place::stereo || (linear && f0.fixed()))
                            continue;
                        auto& f1 = d1.free[n];
                        float fa = a, fb = b;
                        for (int k = 0; k < f0.sections; ++k)
                        {
                            fa = f0.f[static_cast<size_t> (k)].run (fa);
                            fb = f1.f[static_cast<size_t> (k)].run (fb);
                        }
                        const auto w = weightFor (f0.timing, i);
                        a += w * (fa - a);
                        b += w * (fb - b);
                    }
                    if (d0.anyMidSide)
                    {
                        float m = 0.5f * (a + b), sd = 0.5f * (a - b);
                        for (size_t n = 0; n < static_cast<size_t> (freeBandCount); ++n)
                        {
                            auto& f0 = d0.free[n];
                            if (f0.sections == 0 || f0.place == Place::stereo)
                                continue;
                            auto& v = f0.place == Place::mid ? m : sd;
                            float fv = v;
                            for (int k = 0; k < f0.sections; ++k)
                                fv = f0.f[static_cast<size_t> (k)].run (fv);
                            v += weightFor (f0.timing, i) * (fv - v);
                        }
                        a = m + sd;
                        b = m - sd;
                    }
                    l[i] = a;
                    r[i] = b;
                }
            }

            /** How much a band of this timing works on sample i of the current step. */
            [[nodiscard]] float weightFor (Timing t, int i) const noexcept
            {
                const auto h = hitWeight[static_cast<size_t> (i)];
                return t == Timing::hits ? h : t == Timing::tails ? 1.0f - h : 1.0f;
            }

            /** Hits and tails (ADR-0108): the power over the last 5 ms against the last 60 ms. While the
                short one is clearly above the long one, a sound is starting (a hit): from 1.5 dB above,
                fully at 7.5 dB. A held or fading sound is a tail. */
            void followHits (const float* l, const float* r, int count) noexcept
            {
                const auto sr = static_cast<float> (sampleRate);
                const auto coef = [sr] (float ms) { return 1.0f - std::exp (-1.0f / std::max (1.0f, ms * 0.001f * sr)); };
                const auto fast = coef (5.0f), slow = coef (60.0f), smooth = coef (2.0f);
                for (int i = 0; i < count; ++i)
                {
                    const auto x = 0.5f * (l[i] + r[i]);
                    fastEnv += (x * x - fastEnv) * fast;
                    slowEnv += (x * x - slowEnv) * slow;
                    const auto ratioDb = 10.0f * std::log10 ((fastEnv + 1.0e-10f) / (slowEnv + 1.0e-10f));
                    const auto target = std::clamp ((ratioDb - 1.5f) / 6.0f, 0.0f, 1.0f);
                    hitSmooth += (target - hitSmooth) * smooth;
                    hitWeight[static_cast<size_t> (i)] = hitSmooth;
                }
            }

            /** Synchronous initial linear-phase filter design: every fixed band's magnitude, multiplied. */
            void designFir() noexcept
            {
                const auto& d = channels[0];
                const auto sr = sampleRate;
                fir.setResponse ([&d, sr] (double hz) { return fixedResponseAt (d, sr, hz); }, sr);
                firDirty = false;
                samplesSinceFir = 0;
            }

            void followDynamic (const float* l, const float* r, int count) noexcept
            {
                const auto attack = 1.0f - std::exp (-1.0f / std::max (1.0f, settings.dynAttack * 0.001f * static_cast<float> (sampleRate)));
                const auto release = 1.0f - std::exp (-1.0f / std::max (1.0f, settings.dynRelease * 0.001f * static_cast<float> (sampleRate)));
                for (int i = 0; i < count; ++i)
                {
                    const auto level = std::fabs (detector.run (0.5f * (l[i] + r[i])));
                    envelope += (level - envelope) * (level > envelope ? attack : release);
                }
                const auto levelDb = envelope > 1.0e-6f ? 20.0f * std::log10 (envelope) : -120.0f;
                const auto target = dynamicGainFor (settings, levelDb) * settings.amount;
                if (std::abs (target - dynamicGain) > 0.01f)
                    setDynamicGain (target);
            }

            void setDynamicGain (float db) noexcept
            {
                const bool wasOn = std::abs (dynamicGain) > 0.01f;
                dynamicGain = db;
                const bool on = std::abs (db) > 0.01f;
                for (auto& d : channels)
                {
                    if (on && ! wasOn)
                        d.dynamic.clear();
                    d.dynamicOn = on;
                    if (on)
                        d.dynamic.peak (sampleRate, std::clamp (static_cast<double> (settings.dynFreq), 10.0, sampleRate * 0.45),
                                        std::clamp (settings.dynQ, minQ, maxQ), db);
                }
            }

            void updateDesign() noexcept
            {
                bool changed = false;
                for (size_t i = 0; i < cached.size(); ++i)
                {
                    const auto v = param (static_cast<int> (i));
                    if (v != cached[i])
                    {
                        cached[i] = v;
                        changed = true;
                    }
                }
                if (! changed)
                    return;
                const auto s = Settings::fromValues (cached);
                if (s.dynFreq != settings.dynFreq || s.dynQ != settings.dynQ)
                    detector.bandPass (sampleRate, std::clamp (static_cast<double> (s.dynFreq), 10.0, sampleRate * 0.45),
                                       std::clamp (s.dynQ, minQ, maxQ));
                settings = s;
                for (auto& d : channels)
                {
                    // Keep the filter state so a moving handle does not click; only the coefficients change.
                    Design fresh;
                    design (s, sampleRate, fresh);
                    auto copyCoefficients = [] (Biquad& to, const Biquad& from)
                    {
                        to.b0 = from.b0; to.b1 = from.b1; to.b2 = from.b2; to.a1 = from.a1; to.a2 = from.a2;
                    };
                    for (size_t k = 0; k < 2; ++k)
                    {
                        copyCoefficients (d.lowCut[k], fresh.lowCut[k]);
                        copyCoefficients (d.highCut[k], fresh.highCut[k]);
                    }
                    for (size_t b = 0; b < static_cast<size_t> (bandCount); ++b)
                    {
                        if (fresh.bandOn[b] && ! d.bandOn[b])
                            d.bands[b].clear();
                        copyCoefficients (d.bands[b], fresh.bands[b]);
                    }
                    for (size_t b = 0; b < static_cast<size_t> (freeBandCount); ++b)
                    {
                        auto& to = d.free[b];
                        const auto& from = fresh.free[b];
                        if (from.sections != to.sections || from.place != to.place)
                            for (auto& f : to.f) f.clear();
                        for (size_t k = 0; k < to.f.size(); ++k)
                            copyCoefficients (to.f[k], from.f[k]);
                        to.sections = from.sections;
                        to.place = from.place;
                        to.timing = from.timing;
                    }
                    d.anyFree = fresh.anyFree;
                    d.anyTimed = fresh.anyTimed;
                    d.anyMidSide = fresh.anyMidSide;
                    if (fresh.useLowCut && ! d.useLowCut) for (auto& f : d.lowCut) f.clear();
                    if (fresh.useHighCut && ! d.useHighCut) for (auto& f : d.highCut) f.clear();
                    d.cutSections = fresh.cutSections;
                    d.useLowCut = fresh.useLowCut;
                    d.useHighCut = fresh.useHighCut;
                    d.bandOn = fresh.bandOn;
                    d.output = fresh.output;
                }
                setDynamicGain (settings.dynamicOn() ? dynamicGain : 0.0f);
                if (settings.linearPhase)
                {
                    if (! wasLinear)
                    {
                        fir.reset();
                        for (auto& line : dryLine) std::fill (line.begin(), line.end(), 0.0f);
                        samplesSinceFir = std::numeric_limits<int>::max() / 2;
                    }
                    firDirty = true;
                }
                wasLinear = settings.linearPhase;
                if (settings.resEnabled && ! wasResEnabled)
                    resStage.reset();
                wasResEnabled = settings.resEnabled;
                matchGain = settings.matchLevel ? std::pow (10.0f, matchGainDb (settings, sampleRate) / 20.0f) : 1.0f;
            }

            double sampleRate = 48000.0;
            std::array<Design, 2> channels {};
            std::vector<float> cached;   // sized in the constructor, never resized on the audio thread
            Settings settings {};
            Biquad detector {};
            float envelope = 0.0f, dynamicGain = 0.0f, matchGain = 1.0f;
            detail::Glide outputGlide;
            std::array<std::array<float, 32>, 2> dry {};   // the input of the current step, for Hear the change
            std::array<float, 32> hitWeight {};            // 0 in a tail, 1 on a hit, per sample of the step
            float fastEnv = 0.0f, slowEnv = 0.0f, hitSmooth = 0.0f;
            detail::LinearPhaseFir<linearPhaseTaps, linearPhaseBlock> fir;
            std::shared_ptr<AsyncFirJob> asyncJob;
            std::array<std::vector<float>, 2> dryLine;     // linearPhaseLatency long, sized in prepare
            std::array<std::array<float, chunk>, 2> delayedDry {};
            int dryPos = 0, samplesSinceFir = 0;
            bool firDirty = false, wasLinear = false;
            AdaptiveResonanceStage resStage;
            bool wasResEnabled = false;

        public:
            int copyResonanceCurve (float* destDb, int count) const noexcept
            {
                return settings.resEnabled ? resStage.copyCurve (destDb, count) : 0;
            }

            int copyInput (float* dest, int count) const noexcept
            {
                const auto filled = inputFilled.load (std::memory_order_relaxed);
                count = std::min ({ count, filled, inputHistory });
                const auto end = inputWrite.load (std::memory_order_acquire);
                for (int i = 0; i < count; ++i)
                    dest[i] = input[static_cast<size_t> ((end - count + i + inputHistory) % inputHistory)].load (std::memory_order_relaxed);
                return count;
            }

            void copyLiveTelemetry (LiveTelemetry& dest) const noexcept
            {
                dest.outputPeakLinearL = livePeakL.exchange (0.0f, std::memory_order_relaxed);
                dest.outputPeakLinearR = livePeakR.exchange (0.0f, std::memory_order_relaxed);
                dest.dynamicGainDb = liveDynGainDb.load (std::memory_order_relaxed);
                dest.hitWeight = liveHitWeight.load (std::memory_order_relaxed);
                dest.resMaxCutDb = liveResMaxCutDb.load (std::memory_order_relaxed);
                dest.active = liveActive.load (std::memory_order_acquire);
            }

        private:
            std::array<std::atomic<float>, inputHistory> input {};
            std::atomic<int> inputWrite { 0 }, inputFilled { 0 };
            mutable std::atomic<float> livePeakL { 0.0f }, livePeakR { 0.0f };
            std::atomic<float> liveDynGainDb { 0.0f }, liveHitWeight { 0.0f }, liveResMaxCutDb { 0.0f };
            std::atomic<bool> liveActive { false };
        };
    }

    bool isShelf (int band) noexcept { return band == 0 || band == bandCount - 1; }

    int freqIndex (int band) noexcept
    {
        // 4 fixed parameters, then per band: freq, gain and (bells only) Q.
        if (band < 0 || band >= bandCount) return -1;
        int index = 4;
        for (int b = 0; b < band; ++b)
            index += isShelf (b) ? 2 : 3;
        return index;
    }
    int gainIndex (int band) noexcept { const auto f = freqIndex (band); return f < 0 ? -1 : f + 1; }
    int qIndex (int band) noexcept { const auto f = freqIndex (band); return f < 0 || isShelf (band) ? -1 : f + 2; }
    float minFreq (int band) noexcept { return lowestFreq[static_cast<size_t> (std::clamp (band, 0, bandCount - 1))]; }
    float maxFreq (int band) noexcept { return highestFreq[static_cast<size_t> (std::clamp (band, 0, bandCount - 1))]; }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list = makeSpecs();
        return list;
    }

    static_assert (dynFreqIndex == 4 + 2 * 2 + 3 * (bandCount - 2), "the dynamic band follows the seven bands");
    static_assert (freeBaseIndex == dynReleaseIndex + 1, "the free bands follow the dynamic band");
    static_assert (resListenIndex + 1 <= maxParams, "every Studio EQ parameter fits");

    Settings Settings::fromValues (const std::vector<float>& values)
    {
        const auto& sp = specs();
        auto value = [&] (int index)
        {
            const auto i = static_cast<size_t> (index);
            return std::clamp (i < values.size() ? values[i] : sp[i].defaultValue, sp[i].min, sp[i].max);
        };
        Settings s;
        s.lowCut = value (lowCutIndex);
        s.highCut = value (highCutIndex);
        s.steep = value (steepIndex) >= 0.5f;
        s.outputDb = value (outputIndex);
        for (int b = 0; b < bandCount; ++b)
        {
            const auto i = static_cast<size_t> (b);
            s.freq[i] = value (freqIndex (b));
            s.gain[i] = value (gainIndex (b));
            s.q[i] = isShelf (b) ? 1.0f : value (qIndex (b));
        }
        s.dynFreq = value (dynFreqIndex);
        s.dynQ = value (dynQIndex);
        s.dynThreshold = value (dynThresholdIndex);
        s.dynRange = value (dynRangeIndex);
        s.dynAttack = value (dynAttackIndex);
        s.dynRelease = value (dynReleaseIndex);
        for (int b = 0; b < freeBandCount; ++b)
        {
            auto& f = s.free[static_cast<size_t> (b)];
            f.shape = static_cast<Shape> (std::lround (value (freeShapeIndex (b))));
            f.freq = value (freeFreqIndex (b));
            f.gain = value (freeGainIndex (b));
            f.q = value (freeQIndex (b));
            f.slope = static_cast<int> (std::lround (value (freeSlopeIndex (b))));
            f.place = static_cast<Place> (std::lround (value (freePlaceIndex (b))));
            f.timing = static_cast<Timing> (std::lround (value (freeTimingIndex (b))));
        }
        s.amount = value (amountIndex) / 100.0f;
        s.matchLevel = value (matchLevelIndex) >= 0.5f;
        s.hearChange = value (hearChangeIndex) >= 0.5f;
        s.linearPhase = value (linearPhaseIndex) >= 0.5f;
        s.resEnabled = value (resEnabledIndex) >= 0.5f;
        s.resLowHz = value (resLowHzIndex);
        s.resHighHz = value (resHighHzIndex);
        s.resSens = value (resSensIndex);
        s.resMaxCutDb = value (resMaxCutIndex);
        s.resAttackMs = value (resAttackIndex);
        s.resReleaseMs = value (resReleaseIndex);
        s.resTransientProtect = value (resTransientIndex);
        s.resListen = value (resListenIndex) >= 0.5f;
        return s;
    }

    float dynamicGainFor (const Settings& s, float levelDb) noexcept
    {
        // About 2:1 above the threshold, never past the range.
        const auto over = levelDb - s.dynThreshold;
        if (! s.dynamicOn() || over <= 0.0f)
            return 0.0f;
        return std::copysign (std::min (std::abs (s.dynRange), over * 0.5f), s.dynRange);
    }

    float responseDb (const Settings& s, double frequencyHz, double sampleRate, float dynamicGainDb)
    {
        Design d;
        design (s, sampleRate, d, dynamicGainDb);
        const auto w = 2.0 * std::numbers::pi * std::clamp (frequencyHz, 1.0, sampleRate * 0.499) / sampleRate;
        double mag = d.output;
        for (int k = 0; k < d.cutSections; ++k)
        {
            if (d.useLowCut) mag *= magnitude (d.lowCut[static_cast<size_t> (k)], w);
            if (d.useHighCut) mag *= magnitude (d.highCut[static_cast<size_t> (k)], w);
        }
        for (size_t b = 0; b < static_cast<size_t> (bandCount); ++b)
            if (d.bandOn[b])
                mag *= magnitude (d.bands[b], w);
        if (d.dynamicOn)
            mag *= magnitude (d.dynamic, w);
        for (const auto& fb : d.free)
            for (int k = 0; k < fb.sections; ++k)
                mag *= magnitude (fb.f[static_cast<size_t> (k)], w);
        auto db = 20.0 * std::log10 (std::max (mag, 1.0e-9));
        if (s.matchLevel)
            db += matchGainDb (s, sampleRate);
        return static_cast<float> (db);
    }

    float freeBandResponseDb (const Settings& s, int band, double frequencyHz, double sampleRate)
    {
        if (band < 0 || band >= freeBandCount)
            return 0.0f;
        Design::Free fb;
        designFree (s.free[static_cast<size_t> (band)], s.amount, sampleRate, fb);
        const auto w = 2.0 * std::numbers::pi * std::clamp (frequencyHz, 1.0, sampleRate * 0.499) / sampleRate;
        double mag = 1.0;
        for (int k = 0; k < fb.sections; ++k)
            mag *= magnitude (fb.f[static_cast<size_t> (k)], w);
        return static_cast<float> (20.0 * std::log10 (std::max (mag, 1.0e-9)));
    }

    float matchGainDb (const Settings& settings, double sampleRate)
    {
        // The curve without output or matching, averaged at 1/3-octave steps from 50 Hz to 10 kHz.
        auto s = settings;
        s.outputDb = 0.0f;
        s.matchLevel = false;
        double sum = 0.0;
        int n = 0;
        for (double f = 50.0; f <= 10000.0 * 1.01; f *= std::pow (2.0, 1.0 / 3.0), ++n)
            sum += responseDb (s, f, sampleRate);
        return static_cast<float> (std::clamp (-sum / std::max (1, n), -24.0, 24.0));
    }

    const char* shapeName (Shape s) noexcept
    {
        switch (s)
        {
            case Shape::off:       return "Off";
            case Shape::bell:      return "Bell";
            case Shape::lowShelf:  return "Low shelf";
            case Shape::highShelf: return "High shelf";
            case Shape::lowCut:    return "Low cut";
            case Shape::highCut:   return "High cut";
            case Shape::notch:     return "Notch";
        }
        return "Off";
    }

    const char* timingName (Timing t) noexcept
    {
        switch (t)
        {
            case Timing::hits:   return "Hits";
            case Timing::tails:  return "Tails";
            case Timing::always: break;
        }
        return "Always";
    }

    const char* placeName (Place p) noexcept
    {
        switch (p)
        {
            case Place::stereo: return "Stereo";
            case Place::mid:    return "Mid";
            case Place::side:   return "Side";
        }
        return "Stereo";
    }

    std::unique_ptr<Effect> create() { return std::make_unique<StudioEqEffect>(); }

    int readInput (const Effect& fx, float* dest, int count) noexcept
    {
        const auto* eq = dynamic_cast<const StudioEqEffect*> (&fx);
        return eq != nullptr && dest != nullptr && count > 0 ? eq->copyInput (dest, count) : 0;
    }

    int readResonanceCurve (const Effect& fx, float* destDb, int count) noexcept
    {
        const auto* eq = dynamic_cast<const StudioEqEffect*> (&fx);
        return eq != nullptr && destDb != nullptr && count > 0 ? eq->copyResonanceCurve (destDb, count) : 0;
    }

    bool readLiveTelemetry (const Effect& fx, LiveTelemetry& dest) noexcept
    {
        const auto* eq = dynamic_cast<const StudioEqEffect*> (&fx);
        if (eq == nullptr)
            return false;
        eq->copyLiveTelemetry (dest);
        return true;
    }
}
