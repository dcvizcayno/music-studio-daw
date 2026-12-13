#include <ms/dsp/StudioEq.h>

#include "Biquad.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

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
            return s;
        }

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
        };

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
                if (b == 0)                  d.bands[i].lowShelf (sr, f, s.gain[i]);
                else if (b == bandCount - 1) d.bands[i].highShelf (sr, f, s.gain[i]);
                else                         d.bands[i].peak (sr, f, std::clamp (s.q[i], minQ, maxQ), s.gain[i]);
            }
            d.dynamicOn = std::abs (dynamicGainDb) > 0.01f;
            if (d.dynamicOn)
                d.dynamic.peak (sr, clampF (s.dynFreq), std::clamp (s.dynQ, minQ, maxQ), dynamicGainDb);
            d.output = std::pow (10.0f, s.outputDb / 20.0f);
        }

        double magnitude (const Biquad& f, double w) noexcept
        {
            const std::complex<double> z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
            const auto num = f.b0 + f.b1 * z1 + f.b2 * z2;
            const auto den = 1.0 + f.a1 * z1 + f.a2 * z2;
            return std::abs (num / den);
        }

        class StudioEqEffect final : public Effect
        {
        public:
            StudioEqEffect() : Effect (EffectType::studioEq) { cached.assign (specs().size(), -1.0e9f); }

            void prepare (double sr, int) override
            {
                sampleRate = sr;
                std::fill (cached.begin(), cached.end(), -1.0e9f);
                settings.dynFreq = -1.0f;   // the next update designs the detector at this rate
                reset();
            }
            void reset() noexcept override
            {
                for (auto& d : channels)
                {
                    for (auto& f : d.lowCut) f.clear();
                    for (auto& f : d.highCut) f.clear();
                    for (auto& f : d.bands) f.clear();
                    d.dynamic.clear();
                }
                detector.clear();
                envelope = 0.0f;
            }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                updateDesign();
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
                    for (size_t c = 0; c < 2; ++c)
                    {
                        auto& d = channels[c];
                        auto* x = io[c] + start;
                        for (int i = 0; i < count; ++i)
                        {
                            float s = x[i];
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
                            x[i] = s * d.output;
                        }
                    }
                }
                reduction.store (dynamicGain, std::memory_order_relaxed);
            }

        private:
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
                const auto target = dynamicGainFor (settings, levelDb);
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
                    if (fresh.useLowCut && ! d.useLowCut) for (auto& f : d.lowCut) f.clear();
                    if (fresh.useHighCut && ! d.useHighCut) for (auto& f : d.highCut) f.clear();
                    d.cutSections = fresh.cutSections;
                    d.useLowCut = fresh.useLowCut;
                    d.useHighCut = fresh.useHighCut;
                    d.bandOn = fresh.bandOn;
                    d.output = fresh.output;
                }
                setDynamicGain (settings.dynamicOn() ? dynamicGain : 0.0f);
            }

            double sampleRate = 48000.0;
            std::array<Design, 2> channels {};
            std::vector<float> cached;   // sized in the constructor, never resized on the audio thread
            Settings settings {};
            Biquad detector {};
            float envelope = 0.0f, dynamicGain = 0.0f;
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
        return static_cast<float> (20.0 * std::log10 (std::max (mag, 1.0e-9)));
    }

    std::unique_ptr<Effect> create() { return std::make_unique<StudioEqEffect>(); }
}
