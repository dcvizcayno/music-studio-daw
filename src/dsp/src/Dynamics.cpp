#include <ms/dsp/Dynamics.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::dsp
{
    namespace
    {
        using detail::Biquad;
        using detail::Glide;

        float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }
        float gainToDb (float g) noexcept { return g > 1.0e-6f ? 20.0f * std::log10 (g) : -120.0f; }

        float timeCoef (float timeMs, double sampleRate) noexcept
        {
            const auto samples = std::max (1.0, static_cast<double> (timeMs) * 0.001 * sampleRate);
            return static_cast<float> (1.0 - std::exp (-1.0 / samples));
        }

        struct DialPoint { float dial, ms; };

        /** Log interpolation between measured points of the 1..7 dial (the times from Daniel's preset
            sheet, ADR-0101), so a dial setting means the same time as in his notes. */
        template <size_t N>
        float dialTime (const std::array<DialPoint, N>& points, float dial) noexcept
        {
            dial = std::clamp (dial, points.front().dial, points.back().dial);
            for (size_t i = 1; i < N; ++i)
                if (dial <= points[i].dial)
                {
                    const auto& a = points[i - 1];
                    const auto& b = points[i];
                    const auto t = (dial - a.dial) / (b.dial - a.dial);
                    return a.ms * std::pow (b.ms / a.ms, t);
                }
            return points.back().ms;
        }

        constexpr std::array<DialPoint, 7> attackPoints { { { 1.0f, 0.8f }, { 1.5f, 0.72f }, { 2.5f, 0.55f }, { 3.0f, 0.45f },
                                                            { 3.5f, 0.35f }, { 5.5f, 0.12f }, { 7.0f, 0.02f } } };
        constexpr std::array<DialPoint, 5> releasePoints { { { 1.0f, 1100.0f }, { 5.5f, 150.0f }, { 6.0f, 100.0f },
                                                             { 6.5f, 80.0f }, { 7.0f, 50.0f } } };

        /** Gentle harmonic colour: odd harmonics from a soft curve, even ones from a small
            asymmetry, level-matched for small signals. amount 0 passes the signal untouched. */
        struct Colour
        {
            float dc = 0.0f, dcIn = 0.0f;

            float run (float x, float amount, float dcCoef) noexcept
            {
                if (amount <= 0.0f)
                    return x;
                // Drive grows with the amount; the curve keeps 6 dB of headroom so a hot signal rounds off
                // instead of losing level.
                const auto k = 1.0f + 2.0f * amount;
                const auto soft = 2.0f * std::tanh (k * x * 0.5f) / k;   // |soft| <= 2/k for any input
                // The even-harmonic asymmetry squares the already rounded signal, never the raw input:
                // squaring x itself let +48 dB of Input drive reach +65 dBFS (speaker safety). Small
                // signals sound the same as before, since soft ~ x there.
                const auto shaped = soft + 0.12f * amount * soft * soft;
                // Remove the DC the asymmetric term adds (one-pole high-pass near 5 Hz).
                const auto y = shaped - dcIn + dc * (1.0f - dcCoef);
                dcIn = shaped;
                dc = y;
                return y;
            }
            void clear() noexcept { dc = dcIn = 0.0f; }
        };

        void setKeyFilters (std::array<Biquad, 2>& f, double sr, float hz) noexcept
        {
            for (auto& b : f)
                b.highPass (sr, std::min<double> (hz, sr * 0.45), 0.7071);
        }

        using P = ParamSpec;

        // ---------------------------------------------------------------------------------- FET
        const std::vector<ParamSpec> fetSpecs {
            P { "input",    "Input",    "dB", -12.0f, 48.0f, 0.0f },
            P { "output",   "Output",   "dB", -36.0f, 12.0f, 0.0f },
            P { "attack",   "Attack",   "",   1.0f, 7.0f, 3.0f },
            P { "release",  "Release",  "",   1.0f, 7.0f, 5.0f },
            P { "ratio",    "Ratio",    ":1", 2.0f, 20.0f, 4.0f, true },
            P { "all",      "All",      "",   0.0f, 1.0f, 0.0f, false, true },    // every ratio at once: hard, aggressive
            P { "keyCut",   "Key cut",  "Hz", 20.0f, 500.0f, 20.0f, true },        // low cut on what it listens to; 20 = off
            P { "colour",   "Colour",   "%",  0.0f, 1.0f, 0.3f },
            P { "mix",      "Mix",      "%",  0.0f, 1.0f, 1.0f },
            P { "compress", "Compress", "",   0.0f, 1.0f, 1.0f, false, true } };  // off: only the amp colour

        class Fet final : public Effect
        {
        public:
            Fet() : Effect (EffectType::fetCompressor) {}

            void prepare (double sr, int) override
            {
                sampleRate = sr;
                cachedKeyCut = -1.0f;
                for (auto* g : { &inGlide, &outGlide, &mixGlide }) g->prepare (sr);
                reset();
            }
            void reset() noexcept override
            {
                envelope = 0.0f;
                grDb = 0.0f;
                for (auto& b : key) b.clear();
                for (auto& c : colour) c.clear();
                for (auto* g : { &inGlide, &outGlide, &mixGlide }) g->reset();
            }

            void process (float* l, float* r, int n, const float* scL, const float* scR, double) noexcept override
            {
                const auto inTarget = dbToGain (param (fet::inputIndex)), outTarget = dbToGain (param (fet::outputIndex));
                const auto attack = timeCoef (fet::attackMs (param (fet::attackIndex)), sampleRate);
                const auto release = timeCoef (fet::releaseMs (param (fet::releaseIndex)), sampleRate);
                const bool all = param (fet::allIndex) >= 0.5f;
                const auto ratio = all ? 20.0f : std::max (1.0f, param (fet::ratioIndex));
                const auto knee = all ? 0.0f : 3.0f;
                const auto amount = std::clamp (param (fet::colourIndex), 0.0f, 1.0f) * (all ? 1.5f : 1.0f);
                const auto mixTarget = std::clamp (param (fet::mixIndex), 0.0f, 1.0f);
                const bool compress = param (fet::compressIndex) >= 0.5f;
                const auto keyCut = param (fet::keyCutIndex);
                if (keyCut != cachedKeyCut)
                {
                    cachedKeyCut = keyCut;
                    setKeyFilters (key, sampleRate, keyCut);
                }
                const bool filterKey = keyCut > 20.5f;
                const auto dcCoef = timeCoef (30.0f, sampleRate);
                float deepest = 0.0f;

                for (int i = 0; i < n; ++i)
                {
                    const auto dryL = l[i], dryR = r[i];
                    const auto in = inGlide.next (inTarget), out = outGlide.next (outTarget), mix = mixGlide.next (mixTarget);
                    auto kl = (scL != nullptr ? scL[i] : dryL) * in, kr = (scR != nullptr ? scR[i] : dryR) * in;
                    if (filterKey) { kl = key[0].run (kl); kr = key[1].run (kr); }

                    if (compress)
                    {
                        // Peak detector, soft knee; "all" adds the pumping overshoot of every ratio at once.
                        const auto x = std::max (std::fabs (kl), std::fabs (kr));
                        envelope += (x - envelope) * (x > envelope ? attack : release);
                        const auto over = gainToDb (envelope) - fet::thresholdDb;
                        float target = 0.0f;
                        if (over > knee / 2.0f)
                            target = (1.0f / ratio - 1.0f) * over;
                        else if (knee > 0.0f && over > -knee / 2.0f)
                        {
                            const auto k = over + knee / 2.0f;
                            target = (1.0f / ratio - 1.0f) * k * k / (2.0f * knee);
                        }
                        if (all)
                            target *= 1.25f;
                        grDb = target;
                    }
                    else
                        grDb = 0.0f;

                    const auto g = in * dbToGain (grDb);
                    const auto wetL = colour[0].run (dryL * g, amount, dcCoef) * out;
                    const auto wetR = colour[1].run (dryR * g, amount, dcCoef) * out;
                    l[i] = wetL * mix + dryL * (1.0f - mix);
                    r[i] = wetR * mix + dryR * (1.0f - mix);
                    deepest = std::min (deepest, grDb);
                }
                reduction.store (deepest, std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0;
            float envelope = 0.0f, grDb = 0.0f, cachedKeyCut = -1.0f;
            Glide inGlide, outGlide, mixGlide;
            std::array<Biquad, 2> key {};
            std::array<Colour, 2> colour {};
        };

        // ---------------------------------------------------------------------------------- opto
        const std::vector<ParamSpec> optoSpecs {
            P { "peakReduction", "Peak reduction", "",   0.0f, 100.0f, 40.0f },
            P { "gain",          "Gain",           "",   0.0f, 100.0f, 40.0f },
            P { "limit",         "Limit",          "",   0.0f, 1.0f, 0.0f, false, true },   // off: Compress
            P { "emphasis",      "HF emphasis",    "%",  0.0f, 1.0f, 0.0f },                // listens more to highs (sibilance)
            P { "keyCut",        "Key cut",        "Hz", 20.0f, 500.0f, 20.0f, true },
            P { "colour",        "Colour",         "%",  0.0f, 1.0f, 0.2f },
            P { "mix",           "Mix",            "%",  0.0f, 1.0f, 1.0f } };

        /** Optical-style leveler: an RMS-like detector, a soft knee, a 10 ms attack and a two-stage
            release. The release is quick for short peaks and slows down the longer and deeper it has
            been compressing, the way a light cell keeps glowing. */
        class Opto final : public Effect
        {
        public:
            Opto() : Effect (EffectType::optoLeveler) {}

            void prepare (double sr, int) override
            {
                sampleRate = sr;
                cachedKeyCut = cachedEmphasis = -1.0f;
                makeupGlide.prepare (sr);
                mixGlide.prepare (sr);
                reset();
            }
            void reset() noexcept override
            {
                power = 0.0f;
                grDb = 0.0f;
                memory = 0.0f;
                for (auto& b : key) b.clear();
                for (auto& b : shelf) b.clear();
                for (auto& c : colour) c.clear();
                makeupGlide.reset();
                mixGlide.reset();
            }

            void process (float* l, float* r, int n, const float* scL, const float* scR, double) noexcept override
            {
                const auto threshold = opto::thresholdDb (param (opto::peakReductionIndex));
                const auto makeupTarget = dbToGain (opto::makeupDb (param (opto::gainIndex)));
                const bool limit = param (opto::limitIndex) >= 0.5f;
                const auto ratio = limit ? 10.0f : 3.0f, knee = limit ? 4.0f : 10.0f;
                const auto amount = std::clamp (param (opto::colourIndex), 0.0f, 1.0f) * 0.6f;
                const auto mixTarget = std::clamp (param (opto::mixIndex), 0.0f, 1.0f);
                const auto keyCut = param (opto::keyCutIndex), emphasis = param (opto::emphasisIndex);
                if (keyCut != cachedKeyCut)
                {
                    cachedKeyCut = keyCut;
                    setKeyFilters (key, sampleRate, keyCut);
                }
                if (emphasis != cachedEmphasis)
                {
                    cachedEmphasis = emphasis;
                    for (auto& b : shelf)
                        b.highShelf (sampleRate, std::min (3000.0, sampleRate * 0.45), 12.0 * std::clamp (emphasis, 0.0f, 1.0f));
                }
                const bool filterKey = keyCut > 20.5f, emphasise = emphasis > 0.001f;
                const auto detect = timeCoef (5.0f, sampleRate);
                const auto attack = timeCoef (10.0f, sampleRate);
                const auto fast = timeCoef (60.0f, sampleRate), slow = timeCoef (1500.0f, sampleRate);
                const auto charge = timeCoef (800.0f, sampleRate), discharge = timeCoef (3000.0f, sampleRate);
                const auto dcCoef = timeCoef (30.0f, sampleRate);
                float deepest = 0.0f;

                for (int i = 0; i < n; ++i)
                {
                    const auto dryL = l[i], dryR = r[i];
                    auto kl = scL != nullptr ? scL[i] : dryL, kr = scR != nullptr ? scR[i] : dryR;
                    if (filterKey) { kl = key[0].run (kl); kr = key[1].run (kr); }
                    if (emphasise) { kl = shelf[0].run (kl); kr = shelf[1].run (kr); }

                    power += (0.5f * (kl * kl + kr * kr) - power) * detect;
                    const auto over = 10.0f * std::log10 (std::max (power * 2.0f, 1.0e-12f)) - threshold;
                    float target = 0.0f;
                    if (over > knee / 2.0f)
                        target = (1.0f / ratio - 1.0f) * over;
                    else if (over > -knee / 2.0f)
                    {
                        const auto k = over + knee / 2.0f;
                        target = (1.0f / ratio - 1.0f) * k * k / (2.0f * knee);
                    }

                    // The cell "remembers" how hard it worked: memory 0..1 moves release from fast to slow.
                    const auto depth = std::clamp (-grDb / 6.0f, 0.0f, 1.0f);
                    memory += (depth - memory) * (depth > memory ? charge : discharge);
                    if (target < grDb)
                        grDb += (target - grDb) * attack;
                    else
                        grDb += (target - grDb) * (fast + (slow - fast) * memory);

                    const auto mix = mixGlide.next (mixTarget);
                    const auto g = dbToGain (grDb) * makeupGlide.next (makeupTarget);
                    const auto wetL = colour[0].run (dryL * g, amount, dcCoef);
                    const auto wetR = colour[1].run (dryR * g, amount, dcCoef);
                    l[i] = wetL * mix + dryL * (1.0f - mix);
                    r[i] = wetR * mix + dryR * (1.0f - mix);
                    deepest = std::min (deepest, grDb);
                }
                reduction.store (deepest, std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0;
            float power = 0.0f, grDb = 0.0f, memory = 0.0f, cachedKeyCut = -1.0f, cachedEmphasis = -1.0f;
            Glide makeupGlide, mixGlide;
            std::array<Biquad, 2> key {}, shelf {};
            std::array<Colour, 2> colour {};
        };
    }

    namespace fet
    {
        float attackMs (float dial) noexcept { return dialTime (attackPoints, dial); }
        float releaseMs (float dial) noexcept { return dialTime (releasePoints, dial); }
        const std::vector<ParamSpec>& specs() { return fetSpecs; }
        std::unique_ptr<Effect> create() { return std::make_unique<Fet>(); }
    }

    namespace opto
    {
        float thresholdDb (float peakReduction) noexcept { return -0.5f * std::clamp (peakReduction, 0.0f, 100.0f); }
        float makeupDb (float gain) noexcept { return 0.5f * (std::clamp (gain, 0.0f, 100.0f) - 40.0f); }
        const std::vector<ParamSpec>& specs() { return optoSpecs; }
        std::unique_ptr<Effect> create() { return std::make_unique<Opto>(); }
    }
}
