#include <ms/dsp/Dynamics.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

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

    // =================================================================================================
    // Mr De-esser v5.1
    // =================================================================================================
    namespace
    {
        using deEsser::MonitorMode;

        constexpr const char* kToneProfileChoices =
            "Natural voice|Clear lead|Warm lead|Airy vocal|Backing vocal|Dialogue|Acoustic|Mix bus";
        constexpr const char* kBandShapeChoices = "Bell|Low shelf|High shelf";

        constexpr std::array<const char*, 8> kToneProfileNames {
            "Natural voice", "Clear lead", "Warm lead", "Airy vocal",
            "Backing vocal", "Dialogue", "Acoustic", "Mix bus"
        };

        constexpr std::array<std::array<float, 3>, 8> kToneProfileTargets { {
            { -1.8f,  0.9f,  2.2f }, // Natural voice
            { -2.5f,  2.6f,  2.0f }, // Clear lead
            {  2.7f,  1.3f, -2.5f }, // Warm lead
            { -1.5f, -1.0f,  3.8f }, // Airy vocal
            { -3.0f, -1.6f,  1.8f }, // Backing vocal
            { -2.8f,  3.0f, -1.4f }, // Dialogue
            { -1.5f, -1.9f,  2.3f }, // Acoustic
            {  0.9f, -1.1f,  1.2f }  // Mix bus
        } };

        const std::vector<ParamSpec> deEsserSpecs {
            // Indices 0..4: IMMUTABLE legacy parameter contract
            P { "freq",      "Frequency",     "Hz", 2000.0f, 12000.0f, 6500.0f, true },
            P { "threshold", "Threshold",     "dB", -60.0f,  0.0f,     -28.0f },
            P { "range",     "Range",         "dB", -24.0f,  0.0f,     -8.0f },
            P { "wide",      "Whole",         "",   0.0f,    1.0f,     0.0f,  false, true },
            P { "listen",    "Listen",        "",   0.0f,    1.0f,     0.0f,  false, true },
            // Indices 5..18: Appended v5.1 global extensions (neutral defaults preserve legacy parity)
            P { "focus",     "Six-band mode", "",   0.0f,    1.0f,     0.0f,  false, true },
            P { "ess",       "Sibilance",     "",   0.0f,    1.0f,     1.0f,  false, true },
            P { "tone",      "Tone",          "",   0.0f,    1.0f,     0.0f,  false, true },
            P { "lift",      "Lift",          "%",  0.0f,    100.0f,   62.0f },
            P { "tame",      "Tame",          "%",  0.0f,    100.0f,   52.0f },
            P { "profile",   "Profile",       "",   0.0f,    7.0f,     0.0f,  false, false, kToneProfileChoices },
            P { "low",       "Lows",          "%",  0.0f,    100.0f,   76.0f },
            P { "mid",       "Mids",          "%",  0.0f,    100.0f,   85.0f },
            P { "high",      "Highs",         "%",  0.0f,    100.0f,   80.0f },
            P { "repair",    "De-click",      "",   0.0f,    1.0f,     0.0f,  false, true },
            P { "amount",    "Repair amount", "%",  0.0f,    100.0f,   55.0f },
            P { "skew",      "Frequency skew","%",  -100.0f, 100.0f,   0.0f },
            P { "mix",       "Mix",           "%",  0.0f,    100.0f,   100.0f },
            P { "strength",  "Band scale",    "%",  0.0f,    100.0f,   100.0f },
            // Indices 19..48: Six stable dynamic Focus band slots (active only when focus == 1 && wide == 0)
            P { "on0",    "Band 1 active",    "",   0.0f,    1.0f,     1.0f,    false, true },
            P { "hz0",    "Band 1 frequency", "Hz", 1000.0f, 16000.0f, 3800.0f, true },
            P { "depth0", "Band 1 cut",       "dB", -18.0f,  0.0f,     -3.4f },
            P { "q0",     "Band 1 Q",         "",   0.35f,   12.0f,    3.8f },
            P { "shape0", "Band 1 filter",    "",   0.0f,    2.0f,     0.0f,    false, false, kBandShapeChoices },

            P { "on1",    "Band 2 active",    "",   0.0f,    1.0f,     1.0f,    false, true },
            P { "hz1",    "Band 2 frequency", "Hz", 1000.0f, 16000.0f, 6250.0f, true },
            P { "depth1", "Band 2 cut",       "dB", -18.0f,  0.0f,     -5.0f },
            P { "q1",     "Band 2 Q",         "",   0.35f,   12.0f,    3.8f },
            P { "shape1", "Band 2 filter",    "",   0.0f,    2.0f,     0.0f,    false, false, kBandShapeChoices },

            P { "on2",    "Band 3 active",    "",   0.0f,    1.0f,     1.0f,    false, true },
            P { "hz2",    "Band 3 frequency", "Hz", 1000.0f, 16000.0f, 9600.0f, true },
            P { "depth2", "Band 3 cut",       "dB", -18.0f,  0.0f,     -3.7f },
            P { "q2",     "Band 3 Q",         "",   0.35f,   12.0f,    3.8f },
            P { "shape2", "Band 3 filter",    "",   0.0f,    2.0f,     0.0f,    false, false, kBandShapeChoices },

            P { "on3",    "Band 4 active",    "",   0.0f,    1.0f,     0.0f,    false, true },
            P { "hz3",    "Band 4 frequency", "Hz", 1000.0f, 16000.0f, 2200.0f, true },
            P { "depth3", "Band 4 cut",       "dB", -18.0f,  0.0f,     -3.0f },
            P { "q3",     "Band 4 Q",         "",   0.35f,   12.0f,    3.8f },
            P { "shape3", "Band 4 filter",    "",   0.0f,    2.0f,     0.0f,    false, false, kBandShapeChoices },

            P { "on4",    "Band 5 active",    "",   0.0f,    1.0f,     0.0f,    false, true },
            P { "hz4",    "Band 5 frequency", "Hz", 1000.0f, 16000.0f, 5100.0f, true },
            P { "depth4", "Band 5 cut",       "dB", -18.0f,  0.0f,     -3.0f },
            P { "q4",     "Band 5 Q",         "",   0.35f,   12.0f,    3.8f },
            P { "shape4", "Band 5 filter",    "",   0.0f,    2.0f,     0.0f,    false, false, kBandShapeChoices },

            P { "on5",    "Band 6 active",    "",   0.0f,    1.0f,     0.0f,    false, true },
            P { "hz5",    "Band 6 frequency", "Hz", 1000.0f, 16000.0f, 13000.0f, true },
            P { "depth5", "Band 6 cut",       "dB", -18.0f,  0.0f,     -3.0f },
            P { "q5",     "Band 6 Q",         "",   0.35f,   12.0f,    3.8f },
            P { "shape5", "Band 6 filter",    "",   0.0f,    2.0f,     0.0f,    false, false, kBandShapeChoices }
        };

        struct BiquadCoeffs
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        };

        /** Computes RBJ biquad coefficients matching HTML bi(kind, rate, hz, db, q):
            kind: 0=HPF, 1=LPF, 2=LowShelf, 3=Bell/Peak, 4=HighShelf. */
        BiquadCoeffs makeDeEsserCoeffs (int kind, double sr, double hz, double gainDbVal, double qVal) noexcept
        {
            const double safeSr = std::max (8000.0, sr);
            const double f = std::clamp (hz, 15.0, safeSr * 0.45);
            const double q = std::clamp (qVal, 0.2, 24.0);
            const double w = 2.0 * std::numbers::pi * f / safeSr;
            const double s = std::sin (w);
            const double c = std::cos (w);
            const double a = s / (2.0 * q);
            const double A = std::pow (10.0, gainDbVal / 40.0);
            const double p = A + 1.0;
            const double m = A - 1.0;
            const double sA = std::sqrt (2.0 * A) * s;

            double nb0 = 1.0, nb1 = 0.0, nb2 = 0.0, na0 = 1.0, na1 = 0.0, na2 = 0.0;
            if (kind == 0 || kind == 1)
            {
                const double k = 0.5 * (1.0 + (kind == 0 ? c : -c));
                nb0 = k;
                nb1 = (kind == 0 ? -2.0 : 2.0) * k;
                nb2 = k;
                na0 = 1.0 + a;
                na1 = -2.0 * c;
                na2 = 1.0 - a;
            }
            else if (kind == 2) // Low shelf
            {
                nb0 = A * (p - m * c + sA);
                nb1 = 2.0 * A * (m - p * c);
                nb2 = A * (p - m * c - sA);
                na0 = p + m * c + sA;
                na1 = -2.0 * (m + p * c);
                na2 = p + m * c - sA;
            }
            else if (kind == 3) // Bell / Peak
            {
                nb0 = 1.0 + a * A;
                nb1 = -2.0 * c;
                nb2 = 1.0 - a * A;
                na0 = 1.0 + a / A;
                na1 = -2.0 * c;
                na2 = 1.0 - a / A;
            }
            else // High shelf (kind == 4)
            {
                nb0 = A * (p + m * c + sA);
                nb1 = -2.0 * A * (m + p * c);
                nb2 = A * (p + m * c - sA);
                na0 = p - m * c + sA;
                na1 = 2.0 * (m - p * c);
                na2 = p - m * c - sA;
            }
            if (std::abs (na0) < 1.0e-12)
                return {};
            return { nb0 / na0, nb1 / na0, nb2 / na0, na1 / na0, na2 / na0 };
        }

        double evalBiquadMagDb (const BiquadCoeffs& b, double sr, double freqHz) noexcept
        {
            const double safeSr = std::max (8000.0, sr);
            const double w = 2.0 * std::numbers::pi * std::clamp (freqHz, 1.0, safeSr * 0.499) / safeSr;
            const double c = std::cos (w);
            const double s = std::sin (w);
            const double c2 = std::cos (2.0 * w);
            const double s2 = std::sin (2.0 * w);
            const double num = std::hypot (b.b0 + b.b1 * c + b.b2 * c2, b.b1 * s + b.b2 * s2);
            const double den = std::max (1.0e-8, std::hypot (1.0 + b.a1 * c + b.a2 * c2, b.a1 * s + b.a2 * s2));
            const double ratio = num / den;
            return ratio > 1.0e-6 ? 20.0 * std::log10 (ratio) : -120.0;
        }

        struct SmoothStereoBiquad
        {
            BiquadCoeffs cur {};
            double z1[2] { 0.0, 0.0 };
            double z2[2] { 0.0, 0.0 };
            bool initialized = false;

            void clear() noexcept
            {
                cur = {};
                z1[0] = z1[1] = 0.0;
                z2[0] = z2[1] = 0.0;
                initialized = false;
            }

            void processBlock (float* l, float* r, int start, int count, const BiquadCoeffs& target) noexcept
            {
                if (count <= 0)
                    return;
                if (! initialized)
                {
                    cur = target;
                    initialized = true;
                }
                const double inv = 1.0 / static_cast<double> (count);
                const double d0 = (target.b0 - cur.b0) * inv;
                const double d1 = (target.b1 - cur.b1) * inv;
                const double d2 = (target.b2 - cur.b2) * inv;
                const double da1 = (target.a1 - cur.a1) * inv;
                const double da2 = (target.a2 - cur.a2) * inv;

                double b0 = cur.b0, b1 = cur.b1, b2 = cur.b2, a1 = cur.a1, a2 = cur.a2;
                double lz1 = z1[0], lz2 = z2[0];
                double rz1 = z1[1], rz2 = z2[1];
                for (int i = 0; i < count; ++i)
                {
                    const int idx = start + i;
                    const double xl = std::isfinite (l[idx]) ? static_cast<double> (l[idx]) : 0.0;
                    const double yl = b0 * xl + lz1;
                    lz1 = b1 * xl - a1 * yl + lz2;
                    lz2 = b2 * xl - a2 * yl;
                    l[idx] = std::isfinite (yl) ? static_cast<float> (yl) : 0.0f;

                    const double xr = std::isfinite (r[idx]) ? static_cast<double> (r[idx]) : 0.0;
                    const double yr = b0 * xr + rz1;
                    rz1 = b1 * xr - a1 * yr + rz2;
                    rz2 = b2 * xr - a2 * yr;
                    r[idx] = std::isfinite (yr) ? static_cast<float> (yr) : 0.0f;

                    b0 += d0; b1 += d1; b2 += d2; a1 += da1; a2 += da2;
                }
                if (! std::isfinite (lz1) || ! std::isfinite (lz2)) { lz1 = lz2 = 0.0; }
                if (! std::isfinite (rz1) || ! std::isfinite (rz2)) { rz1 = rz2 = 0.0; }
                z1[0] = lz1; z2[0] = lz2;
                z1[1] = rz1; z2[1] = rz2;
                cur = target;
            }
        };

        class DeEsserV51 final : public Effect
        {
        public:
            static constexpr int kTelemetryRingSize = 65536; // ~1.36 s at 48 kHz for 8192-pt FFT & multi-window Learn
            static constexpr int kTelemetryRingMask = kTelemetryRingSize - 1;
            static constexpr int kDeclickRingSize   = 64;
            static constexpr int kDeclickRingMask   = kDeclickRingSize - 1;
            static constexpr int kSubBlock          = 32;

            DeEsserV51() : Effect (EffectType::deEsser) {}

            void prepare (double sr, int) override
            {
                sampleRate = sr > 1000.0 ? sr : 48000.0;
                activeSampleRate.store (sampleRate, std::memory_order_relaxed);
                reset();
            }

            void reset() noexcept override
            {
                for (auto& ch : lows) for (auto& b : ch) b.clear();
                for (auto& ch : highs) for (auto& b : ch) b.clear();
                detector.clear();
                envelope = 0.0f;
                gainDb = 0.0f;
                lastFreq = -1.0f;
                reduction.store (0.0f, std::memory_order_relaxed);

                // Reset v5.1 extension DSP state
                for (int j = 0; j < deEsser::numFocusBands; ++j)
                {
                    bandDet[static_cast<size_t> (j)].clear();
                    bandFilter[static_cast<size_t> (j)].clear();
                    bandDetFreq[static_cast<size_t> (j)] = -1.0f;
                    bandDetQ[static_cast<size_t> (j)] = -1.0f;
                    bandDetShape[static_cast<size_t> (j)] = -1;
                    bandPeakTail[static_cast<size_t> (j)] = 0.0f;
                    bandCurrentDb[static_cast<size_t> (j)] = 0.0f;
                    bandRedAtomics[static_cast<size_t> (j)].store (0.0f, std::memory_order_relaxed);
                }

                toneLowLp.clear();
                toneMidHp.clear();
                toneMidLp.clear();
                toneHighHp.clear();
                toneFiltersPrepared = false;
                for (int j = 0; j < 3; ++j)
                {
                    toneEqFilter[static_cast<size_t> (j)].clear();
                    toneRmsAcc[static_cast<size_t> (j)] = 0.0;
                    toneEnvDb[static_cast<size_t> (j)] = 0.0f;
                    toneEqAtomics[static_cast<size_t> (j)].store (0.0f, std::memory_order_relaxed);
                }
                toneRmsCount = 0;

                clearDeclickRing();
                lastRepairActive = false;
                repairCountAtomic.store (0u, std::memory_order_relaxed);

                // Reset telemetry ring
                ringL.fill (0.0f);
                ringR.fill (0.0f);
                ringWriteHead.store (0u, std::memory_order_release);
            }

            int latencySamples() const noexcept override
            {
                return param (deEsser::repairIndex) >= 0.5f ? deEsser::declickLookaheadSamples : 0;
            }

            std::string saveState() const override
            {
                return "ms.deesser.v2";
            }

            void loadState (std::string_view state) override
            {
                // Forward/backward compatible versioned state hook: empty (legacy projects) or ms.deesser.v*
                // Persistent settings live in the appended ParamSpecs so automation, presets, A/B, and Undo
                // stay unified. Temporary monitoring & repair count are intentionally never persisted.
                if (state.empty())
                    monitorModeAtomic.store (0, std::memory_order_relaxed);
            }

            void process (float* l, float* r, int n, const float*, const float*, double) noexcept override
            {
                if (n <= 0 || l == nullptr || r == nullptr)
                    return;

                // 1. Always push raw stereo input into lock-free ring buffer (ZERO audio mutation, ZERO alloc/lock)
                {
                    std::uint64_t wh = ringWriteHead.load (std::memory_order_relaxed);
                    for (int i = 0; i < n; ++i)
                    {
                        const size_t idx = static_cast<size_t> (wh & static_cast<std::uint64_t> (kTelemetryRingMask));
                        ringL[idx] = std::isfinite (l[i]) ? l[i] : 0.0f;
                        ringR[idx] = std::isfinite (r[i]) ? r[i] : 0.0f;
                        ++wh;
                    }
                    ringWriteHead.store (wh, std::memory_order_release);
                    activeSampleRate.store (sampleRate, std::memory_order_relaxed);
                }

                // 2. Read legacy & extension parameters
                const auto freq = std::clamp (param (deEsser::freqIndex), 2000.0f, static_cast<float> (sampleRate * 0.4));
                if (freq != lastFreq)
                {
                    lastFreq = freq;
                    for (auto& ch : lows) for (auto& b : ch) b.lowPass (sampleRate, freq, 0.7071);
                    for (auto& ch : highs) for (auto& b : ch) b.highPass (sampleRate, freq, 0.7071);
                    detector.highPass (sampleRate, freq, 0.7071);
                }
                const auto threshold = param (deEsser::thresholdIndex);
                const auto range = -std::clamp (param (deEsser::rangeIndex), -24.0f, 0.0f);
                const bool wide = param (deEsser::wideIndex) >= 0.5f;
                const bool listen = param (deEsser::listenIndex) >= 0.5f;

                const bool focusOn = param (deEsser::focusIndex) >= 0.5f;
                const bool essOn = param (deEsser::essIndex) >= 0.5f;
                const bool toneOn = param (deEsser::toneIndex) >= 0.5f;
                const bool repairOn = param (deEsser::repairIndex) >= 0.5f;
                const float mixNorm = std::clamp (param (deEsser::mixIndex), 0.0f, 100.0f) * 0.01f;
                const int monitor = listen ? 0 : monitorModeAtomic.load (std::memory_order_relaxed);

                const bool extensionsNeutral = (! focusOn || wide) && essOn && ! toneOn && ! repairOn
                                            && mixNorm >= 0.99999f && monitor == 0;

                // 3. EXACT legacy DSP path (bit-identical maxDiff == 0.0f when extensions are neutral!)
                if (extensionsNeutral)
                {
                    if (lastRepairActive)
                    {
                        clearDeclickRing();
                        lastRepairActive = false;
                    }
                    const auto attack = timeCoef (0.5f, sampleRate);
                    const auto release = timeCoef (60.0f, sampleRate);
                    const auto smooth = timeCoef (1.0f, sampleRate);
                    float deepest = 0.0f;
                    for (int i = 0; i < n; ++i)
                    {
                        const auto level = std::fabs (detector.run (0.5f * (l[i] + r[i])));
                        envelope += (level - envelope) * (level > envelope ? attack : release);
                        // 4:1 above the threshold, never more than the range.
                        const auto over = gainToDb (envelope) - threshold;
                        const auto target = over > 0.0f ? -std::min (range, over * 0.75f) : 0.0f;
                        gainDb += (target - gainDb) * smooth;
                        deepest = std::min (deepest, gainDb);
                        const auto g = dbToGain (gainDb);
                        if (wide && ! listen)
                        {
                            l[i] *= g;
                            r[i] *= g;
                            continue;
                        }
                        float* io[2] = { l + i, r + i };
                        for (size_t c = 0; c < 2; ++c)
                        {
                            const auto x = *io[c];
                            const auto lo = lows[c][1].run (lows[c][0].run (x));
                            const auto hi = highs[c][1].run (highs[c][0].run (x));
                            *io[c] = listen ? hi : lo + hi * g;
                        }
                    }
                    reduction.store (deepest, std::memory_order_relaxed);
                    for (auto& a : bandRedAtomics) a.store (0.0f, std::memory_order_relaxed);
                    for (auto& a : toneEqAtomics) a.store (0.0f, std::memory_order_relaxed);
                    processCounterAtomic.fetch_add (1u, std::memory_order_release);
                    return;
                }

                // 4. Extended v5.1 DSP path (sub-blocked at 32 samples, zero allocations)
                if (repairOn && ! lastRepairActive)
                {
                    clearDeclickRing();
                    lastRepairActive = true;
                }
                else if (! repairOn && lastRepairActive)
                {
                    clearDeclickRing();
                    lastRepairActive = false;
                }

                if (! toneFiltersPrepared)
                {
                    toneLowLp.lowPass (sampleRate, 320.0, 0.7071);
                    toneMidHp.highPass (sampleRate, 320.0, 0.7071);
                    toneMidLp.lowPass (sampleRate, 3800.0, 0.7071);
                    toneHighHp.highPass (sampleRate, 3800.0, 0.7071);
                    toneFiltersPrepared = true;
                }

                const bool focusMode = focusOn && ! wide && ! listen;
                const float repairAmt = std::clamp (param (deEsser::amountIndex), 0.0f, 100.0f) * 0.01f;
                const float repairSkew = std::clamp (param (deEsser::skewIndex), -100.0f, 100.0f) * 0.01f;
                const float bandScale = std::clamp (param (deEsser::strengthIndex), 0.0f, 100.0f) * 0.01f;
                const float liftPct = std::clamp (param (deEsser::liftIndex), 0.0f, 100.0f);
                const float tamePct = std::clamp (param (deEsser::tameIndex), 0.0f, 100.0f);
                const int profIdx = std::clamp (static_cast<int> (std::lround (param (deEsser::profileIndex))), 0, 7);
                const std::array<float, 3> regionWeights {
                    std::clamp (param (deEsser::lowIndex), 0.0f, 100.0f) * 0.01f,
                    std::clamp (param (deEsser::midIndex), 0.0f, 100.0f) * 0.01f,
                    std::clamp (param (deEsser::highIndex), 0.0f, 100.0f) * 0.01f
                };

                const auto attack = timeCoef (0.5f, sampleRate);
                const auto release = timeCoef (60.0f, sampleRate);
                const auto smooth = timeCoef (1.0f, sampleRate);
                const float rangeParamNeg = std::clamp (param (deEsser::rangeIndex), -24.0f, 0.0f);

                // Pre-update Focus band detector filters if parameters changed
                if (focusMode && essOn)
                {
                    for (int j = 0; j < deEsser::numFocusBands; ++j)
                    {
                        const auto u = static_cast<size_t> (j);
                        if (param (deEsser::bandOnIndex (j)) < 0.5f)
                            continue;
                        const float bh = std::clamp (param (deEsser::bandHzIndex (j)), 1000.0f, static_cast<float> (std::min (16000.0, sampleRate * 0.45)));
                        const int sh = std::clamp (static_cast<int> (std::lround (param (deEsser::bandShapeIndex (j)))), 0, 2);
                        const float bq = (sh == 0) ? std::clamp (param (deEsser::bandQIndex (j)), 0.35f, 12.0f) : 0.7071f;
                        if (bh != bandDetFreq[u] || bq != bandDetQ[u] || sh != bandDetShape[u])
                        {
                            bandDetFreq[u] = bh;
                            bandDetQ[u] = bq;
                            bandDetShape[u] = sh;
                            // Same detector bandpass as HTML: peak(+6 dB) -> [alpha, 0, -alpha, a1, a2]
                            const auto cPeak = makeDeEsserCoeffs (3, sampleRate, bh, 6.0, bq);
                            const double alpha = cPeak.b0 - 1.0;
                            bandDet[u].b0 = alpha;
                            bandDet[u].b1 = 0.0;
                            bandDet[u].b2 = -alpha;
                            bandDet[u].a1 = cPeak.a1;
                            bandDet[u].a2 = cPeak.a2;
                        }
                    }
                }

                float deepestOverall = 0.0f;
                std::array<float, deEsser::numFocusBands> blockBandDeepest { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };

                float drySubL[kSubBlock];
                float drySubR[kSubBlock];
                float fixSubL[kSubBlock];
                float fixSubR[kSubBlock];
                float refSubL[kSubBlock];
                float refSubR[kSubBlock];

                // Per-sub-block decay matched to HTML 256-sample frame constants
                const double frameRatio = static_cast<double> (kSubBlock) / (256.0 * sampleRate / 48000.0);
                const float bandTailDecay = static_cast<float> (std::pow (0.914, frameRatio));
                const float bandSmoothCoef = std::clamp (static_cast<float> (1.0 - std::exp (-static_cast<double> (kSubBlock) / std::max (1.0, 0.005 * sampleRate))), 0.01f, 1.0f);
                const float toneAtkCoef = std::clamp (static_cast<float> (1.0 - std::pow (1.0 - 0.25, frameRatio)), 0.01f, 1.0f);
                const float toneRelCoef = std::clamp (static_cast<float> (1.0 - std::pow (1.0 - 0.075, frameRatio)), 0.005f, 1.0f);

                for (int offset = 0; offset < n; offset += kSubBlock)
                {
                    const int cnt = std::min (kSubBlock, n - offset);

                    // Stage A: Optional De-click (with exact 18-sample lookahead when enabled; 0-sample when off)
                    for (int i = 0; i < cnt; ++i)
                    {
                        const float inL = std::isfinite (l[offset + i]) ? l[offset + i] : 0.0f;
                        const float inR = std::isfinite (r[offset + i]) ? r[offset + i] : 0.0f;

                        if (! repairOn)
                        {
                            drySubL[i] = inL;
                            drySubR[i] = inR;
                            fixSubL[i] = inL;
                            fixSubR[i] = inR;
                        }
                        else
                        {
                            const int wIdx = declickWritePos & kDeclickRingMask;
                            declickRawL[static_cast<size_t> (wIdx)] = inL;
                            declickRawR[static_cast<size_t> (wIdx)] = inR;
                            declickWorkL[static_cast<size_t> (wIdx)] = inL;
                            declickWorkR[static_cast<size_t> (wIdx)] = inR;

                            if (declickCooldown > 0)
                            {
                                --declickCooldown;
                            }
                            else if (repairAmt > 0.0f && declickFilled >= 32)
                            {
                                const int j = declickWritePos - 15;
                                const float lim = 0.014f + 0.102f * (1.0f - repairAmt);
                                const float factor = 3.2f + 3.0f * (1.0f - repairAmt) + 0.8f * repairSkew;

                                bool hit = false;
                                for (int ch = 0; ch < 2 && ! hit; ++ch)
                                {
                                    const auto& raw = (ch == 0) ? declickRawL : declickRawR;
                                    const float c0 = raw[static_cast<size_t> (j & kDeclickRingMask)];
                                    const float cm = raw[static_cast<size_t> ((j - 1) & kDeclickRingMask)];
                                    const float cp = raw[static_cast<size_t> ((j + 1) & kDeclickRingMask)];
                                    const float e = std::fabs (c0 - 0.5f * (cm + cp));
                                    if (e < lim)
                                        continue;

                                    float s = 0.0f;
                                    for (int k = 5; k <= 14; ++k)
                                    {
                                        s += std::fabs (raw[static_cast<size_t> ((j - k) & kDeclickRingMask)]
                                                      - raw[static_cast<size_t> ((j - k - 1) & kDeclickRingMask)]);
                                        s += std::fabs (raw[static_cast<size_t> ((j + k) & kDeclickRingMask)]
                                                      - raw[static_cast<size_t> ((j + k + 1) & kDeclickRingMask)]);
                                    }
                                    if (e <= factor * (s * 0.05f + 0.0015f))
                                        continue;

                                    // Musical false-positive guard: ensure spike stands out above adjacent curvature
                                    // (rejects sustained dense cymbal/hi-hat shimmer and continuous distortion while
                                    // catching true short clicks and mouth pops).
                                    float cSum = 0.0f;
                                    for (int k = 3; k <= 6; ++k)
                                    {
                                        const int jl = j - k;
                                        const int jr = j + k;
                                        cSum += std::fabs (raw[static_cast<size_t> (jl & kDeclickRingMask)]
                                            - 0.5f * (raw[static_cast<size_t> ((jl - 1) & kDeclickRingMask)]
                                                    + raw[static_cast<size_t> ((jl + 1) & kDeclickRingMask)]));
                                        cSum += std::fabs (raw[static_cast<size_t> (jr & kDeclickRingMask)]
                                            - 0.5f * (raw[static_cast<size_t> ((jr - 1) & kDeclickRingMask)]
                                                    + raw[static_cast<size_t> ((jr + 1) & kDeclickRingMask)]));
                                    }
                                    const float cAvg = cSum * 0.125f;
                                    if (e > 2.6f * (cAvg + 0.002f))
                                        hit = true;
                                }

                                if (hit)
                                {
                                    const int xIdx = j - 2;
                                    const int yIdx = j + (repairSkew < -0.3f ? 6 : 4);
                                    const float span = static_cast<float> (yIdx - xIdx);
                                    const float xL = declickWorkL[static_cast<size_t> (xIdx & kDeclickRingMask)];
                                    const float yL = declickWorkL[static_cast<size_t> (yIdx & kDeclickRingMask)];
                                    const float xR = declickWorkR[static_cast<size_t> (xIdx & kDeclickRingMask)];
                                    const float yR = declickWorkR[static_cast<size_t> (yIdx & kDeclickRingMask)];
                                    for (int k = xIdx + 1; k < yIdx; ++k)
                                    {
                                        const float w = static_cast<float> (k - xIdx) / span;
                                        const size_t ku = static_cast<size_t> (k & kDeclickRingMask);
                                        const float interpL = xL * (1.0f - w) + yL * w;
                                        const float interpR = xR * (1.0f - w) + yR * w;
                                        declickWorkL[ku] += repairAmt * (interpL - declickWorkL[ku]);
                                        declickWorkR[ku] += repairAmt * (interpR - declickWorkR[ku]);
                                    }
                                    repairCountAtomic.fetch_add (1u, std::memory_order_relaxed);
                                    declickCooldown = 12;
                                }
                            }

                            const int emitIdx = (declickWritePos - deEsser::declickLookaheadSamples) & kDeclickRingMask;
                            drySubL[i] = declickRawL[static_cast<size_t> (emitIdx)];
                            drySubR[i] = declickRawR[static_cast<size_t> (emitIdx)];
                            fixSubL[i] = declickWorkL[static_cast<size_t> (emitIdx)];
                            fixSubR[i] = declickWorkR[static_cast<size_t> (emitIdx)];

                            ++declickWritePos;
                            if (declickFilled < kDeclickRingSize)
                                ++declickFilled;
                        }
                    }

                    // Initialize working signal from fixed stream
                    for (int i = 0; i < cnt; ++i)
                    {
                        l[offset + i] = fixSubL[i];
                        r[offset + i] = fixSubR[i];
                        refSubL[i] = drySubL[i];
                        refSubR[i] = drySubR[i];
                    }

                    // Stage B: Sibilance detection + reduction (Highs / Whole / Focus)
                    float subDeepestDet = 0.0f;
                    float subGainLin[kSubBlock];
                    for (int i = 0; i < cnt; ++i)
                    {
                        const auto level = std::fabs (detector.run (0.5f * (fixSubL[i] + fixSubR[i])));
                        envelope += (level - envelope) * (level > envelope ? attack : release);
                        const auto over = gainToDb (envelope) - threshold;
                        const auto target = (essOn && over > 0.0f) ? -std::min (range, over * 0.75f) : 0.0f;
                        gainDb += (target - gainDb) * smooth;
                        subDeepestDet = std::min (subDeepestDet, gainDb);
                        subGainLin[i] = dbToGain (gainDb);
                    }

                    if (listen || (essOn && ! wide && ! focusOn))
                    {
                        // Classic Highs split (and Listen pre-Tone high band)
                        for (int i = 0; i < cnt; ++i)
                        {
                            const float xl = fixSubL[i];
                            const float xr = fixSubR[i];
                            const float loL = lows[0][1].run (lows[0][0].run (xl));
                            const float hiL = highs[0][1].run (highs[0][0].run (xl));
                            const float loR = lows[1][1].run (lows[1][0].run (xr));
                            const float hiR = highs[1][1].run (highs[1][0].run (xr));
                            // Phase-matched all-pass reference for exact Delta nulling
                            refSubL[i] = loL + hiL;
                            refSubR[i] = loR + hiR;
                            l[offset + i] = listen ? hiL : loL + hiL * subGainLin[i];
                            r[offset + i] = listen ? hiR : loR + hiR * subGainLin[i];
                        }
                        if (! listen)
                            deepestOverall = std::min (deepestOverall, subDeepestDet);
                    }
                    else if (essOn && wide)
                    {
                        // Classic Whole mode
                        for (int i = 0; i < cnt; ++i)
                        {
                            l[offset + i] = fixSubL[i] * subGainLin[i];
                            r[offset + i] = fixSubR[i] * subGainLin[i];
                        }
                        deepestOverall = std::min (deepestOverall, subDeepestDet);
                    }
                    else if (focusMode && essOn)
                    {
                        // Focus 6-band dynamic EQ gated by main high-frequency detector
                        const float detGate = std::clamp (-subDeepestDet / std::max (0.01f, range), 0.0f, 1.0f);
                        float subBandDeepest = 0.0f;
                        for (int j = 0; j < deEsser::numFocusBands; ++j)
                        {
                            const auto u = static_cast<size_t> (j);
                            if (param (deEsser::bandOnIndex (j)) < 0.5f)
                            {
                                bandCurrentDb[u] *= 0.85f;
                                continue;
                            }
                            float peak = 0.0f;
                            for (int i = 0; i < cnt; ++i)
                                peak = std::max (peak, std::fabs (bandDet[u].run (0.5f * (fixSubL[i] + fixSubR[i]))));

                            bandPeakTail[u] = std::max (peak, bandPeakTail[u] * bandTailDecay);
                            const float bandAmt = std::clamp ((gainToDb (bandPeakTail[u]) - threshold + 14.0f) / 18.0f, 0.0f, 1.0f);
                            const float clampedCut = std::max (rangeParamNeg, std::clamp (param (deEsser::bandDepthIndex (j)), -18.0f, 0.0f));
                            const float targetCutDb = clampedCut * bandScale * bandAmt * detGate;
                            bandCurrentDb[u] += (targetCutDb - bandCurrentDb[u]) * bandSmoothCoef;

                            const float bh = std::clamp (param (deEsser::bandHzIndex (j)), 1000.0f, static_cast<float> (std::min (16000.0, sampleRate * 0.45)));
                            const int sh = std::clamp (static_cast<int> (std::lround (param (deEsser::bandShapeIndex (j)))), 0, 2);
                            const int bKind = (sh == 0) ? 3 : (sh == 1 ? 2 : 4); // Bell, Low shelf, High shelf
                            const float bq = (sh == 0) ? std::clamp (param (deEsser::bandQIndex (j)), 0.35f, 12.0f) : 0.7071f;

                            const auto targetCo = makeDeEsserCoeffs (bKind, sampleRate, bh, bandCurrentDb[u], bq);
                            bandFilter[u].processBlock (l, r, offset, cnt, targetCo);

                            blockBandDeepest[u] = std::min (blockBandDeepest[u], bandCurrentDb[u]);
                            subBandDeepest = std::min (subBandDeepest, bandCurrentDb[u]);
                        }
                        deepestOverall = std::min (deepestOverall, subBandDeepest);
                    }

                    // Stage C: Optional Dynamic Tone (bypassed during Listen)
                    if (toneOn && ! listen)
                    {
                        double eLow = 0.0, eMid = 0.0, eHigh = 0.0;
                        for (int i = 0; i < cnt; ++i)
                        {
                            const float mono = 0.5f * (l[offset + i] + r[offset + i]);
                            const float sLow = toneLowLp.run (mono);
                            const float sMid = toneMidLp.run (toneMidHp.run (mono));
                            const float sHigh = toneHighHp.run (mono);
                            eLow += static_cast<double> (sLow) * static_cast<double> (sLow);
                            eMid += static_cast<double> (sMid) * static_cast<double> (sMid);
                            eHigh += static_cast<double> (sHigh) * static_cast<double> (sHigh);
                        }
                        const double invCnt = 1.0 / static_cast<double> (cnt);
                        const std::array<float, 3> bandLevelDb {
                            gainToDb (static_cast<float> (std::sqrt (eLow * invCnt))),
                            gainToDb (static_cast<float> (std::sqrt (eMid * invCnt))),
                            gainToDb (static_cast<float> (std::sqrt (eHigh * invCnt)))
                        };
                        const auto& prof = kToneProfileTargets[static_cast<size_t> (profIdx)];
                        constexpr std::array<double, 3> toneFreqs { 260.0, 1400.0, 4600.0 };
                        constexpr std::array<double, 3> toneQs    { 0.707, 0.68, 0.707 };
                        constexpr std::array<int, 3>    toneKinds { 2, 3, 4 };

                        for (int j = 0; j < 3; ++j)
                        {
                            const auto u = static_cast<size_t> (j);
                            const float lvl = bandLevelDb[u];
                            const float tgt = prof[u];
                            const float activity = std::clamp ((lvl + 66.0f) / 25.0f, 0.0f, 1.0f);
                            const float ltScale = (tgt > 0.0f ? liftPct : tamePct) / 65.0f;
                            const float levelMod = (tgt > 0.0f)
                                ? std::clamp ((-lvl - 8.0f) / 20.0f, 0.22f, 1.0f)
                                : std::clamp ((lvl + 53.0f) / 25.0f, 0.2f, 1.0f);
                            const float want = tgt * regionWeights[u] * ltScale * activity * levelMod;
                            const float coef = (std::fabs (want) > std::fabs (toneEnvDb[u])) ? toneAtkCoef : toneRelCoef;
                            toneEnvDb[u] += (want - toneEnvDb[u]) * coef;
                            const auto co = makeDeEsserCoeffs (toneKinds[u], sampleRate, toneFreqs[u], toneEnvDb[u], toneQs[u]);
                            toneEqFilter[u].processBlock (l, r, offset, cnt, co);
                        }
                    }
                    else
                    {
                        for (int j = 0; j < 3; ++j)
                            toneEnvDb[static_cast<size_t> (j)] = 0.0f;
                    }

                    // Stage D: Aligned Wet/Dry Mix & Monitor Routing (Listen / Delta / Audition)
                    if (! listen)
                    {
                        if (monitor == static_cast<int> (MonitorMode::audition))
                        {
                            for (int i = 0; i < cnt; ++i)
                            {
                                l[offset + i] = drySubL[i] - fixSubL[i];
                                r[offset + i] = drySubR[i] - fixSubR[i];
                            }
                        }
                        else if (monitor == static_cast<int> (MonitorMode::delta))
                        {
                            for (int i = 0; i < cnt; ++i)
                            {
                                l[offset + i] = (refSubL[i] - l[offset + i]) * mixNorm;
                                r[offset + i] = (refSubR[i] - r[offset + i]) * mixNorm;
                            }
                        }
                        else if (mixNorm < 0.99999f)
                        {
                            for (int i = 0; i < cnt; ++i)
                            {
                                l[offset + i] = drySubL[i] + (l[offset + i] - drySubL[i]) * mixNorm;
                                r[offset + i] = drySubR[i] + (r[offset + i] - drySubR[i]) * mixNorm;
                            }
                        }
                    }
                }

                // Publish lock-free telemetry atomics
                reduction.store (essOn ? deepestOverall : 0.0f, std::memory_order_relaxed);
                for (int j = 0; j < deEsser::numFocusBands; ++j)
                {
                    const auto u = static_cast<size_t> (j);
                    bandRedAtomics[u].store ((focusMode && essOn) ? blockBandDeepest[u] : 0.0f, std::memory_order_relaxed);
                }
                for (int j = 0; j < 3; ++j)
                {
                    const auto u = static_cast<size_t> (j);
                    toneEqAtomics[u].store ((toneOn && ! listen) ? toneEnvDb[u] : 0.0f, std::memory_order_relaxed);
                }
                processCounterAtomic.fetch_add (1u, std::memory_order_release);
            }

            // Lock-free telemetry accessors (called off audio thread)
            void readTelemetrySnapshot (deEsser::TelemetrySnapshot& out) const noexcept
            {
                const auto cnt = processCounterAtomic.load (std::memory_order_acquire);
                out.hasAudio = cnt > 0u;
                out.sampleRate = activeSampleRate.load (std::memory_order_relaxed);
                out.processCounter = cnt;
                out.gainReductionDb = reduction.load (std::memory_order_relaxed);
                for (int j = 0; j < deEsser::numFocusBands; ++j)
                    out.bandReductionDb[static_cast<size_t> (j)] = bandRedAtomics[static_cast<size_t> (j)].load (std::memory_order_relaxed);
                for (int j = 0; j < 3; ++j)
                    out.toneEqDb[static_cast<size_t> (j)] = toneEqAtomics[static_cast<size_t> (j)].load (std::memory_order_relaxed);
                out.repairCount = repairCountAtomic.load (std::memory_order_relaxed);
                out.monitorMode = monitorModeAtomic.load (std::memory_order_relaxed);
            }

            int copyRecentStereo (float* dstL, float* dstR, int maxSamples, double& outSr) const noexcept
            {
                outSr = activeSampleRate.load (std::memory_order_relaxed);
                if (dstL == nullptr || dstR == nullptr || maxSamples <= 0)
                    return 0;
                const std::uint64_t wh = ringWriteHead.load (std::memory_order_acquire);
                const std::uint64_t avail = std::min<std::uint64_t> (wh, static_cast<std::uint64_t> (kTelemetryRingSize));
                const int count = static_cast<int> (std::min<std::uint64_t> (avail, static_cast<std::uint64_t> (maxSamples)));
                const std::uint64_t start = wh - static_cast<std::uint64_t> (count);
                for (int i = 0; i < count; ++i)
                {
                    const size_t idx = static_cast<size_t> ((start + static_cast<std::uint64_t> (i)) & static_cast<std::uint64_t> (kTelemetryRingMask));
                    dstL[i] = ringL[idx];
                    dstR[i] = ringR[idx];
                }
                return count;
            }

            void setMonitorModeAtomic (MonitorMode mode) const noexcept
            {
                monitorModeAtomic.store (static_cast<int> (mode), std::memory_order_relaxed);
            }

            MonitorMode getMonitorModeAtomic() const noexcept
            {
                const int m = monitorModeAtomic.load (std::memory_order_relaxed);
                return (m == 1) ? MonitorMode::delta : (m == 2 ? MonitorMode::audition : MonitorMode::none);
            }

            void resetRepairCountAtomic() const noexcept
            {
                repairCountAtomic.store (0u, std::memory_order_relaxed);
            }

        private:
            void clearDeclickRing() noexcept
            {
                declickRawL.fill (0.0f);
                declickRawR.fill (0.0f);
                declickWorkL.fill (0.0f);
                declickWorkR.fill (0.0f);
                declickWritePos = 0;
                declickFilled = 0;
                declickCooldown = 0;
            }

            double sampleRate = 48000.0;
            // Legacy LR4 crossover + detector state
            std::array<std::array<Biquad, 2>, 2> lows {}, highs {};
            Biquad detector {};
            float envelope = 0.0f, gainDb = 0.0f, lastFreq = -1.0f;

            // Focus 6-band dynamic EQ state
            std::array<Biquad, deEsser::numFocusBands> bandDet {};
            std::array<SmoothStereoBiquad, deEsser::numFocusBands> bandFilter {};
            std::array<float, deEsser::numFocusBands> bandDetFreq { -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f };
            std::array<float, deEsser::numFocusBands> bandDetQ { -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f };
            std::array<int, deEsser::numFocusBands> bandDetShape { -1, -1, -1, -1, -1, -1 };
            std::array<float, deEsser::numFocusBands> bandPeakTail {};
            std::array<float, deEsser::numFocusBands> bandCurrentDb {};

            // Dynamic Tone state
            Biquad toneLowLp {}, toneMidHp {}, toneMidLp {}, toneHighHp {};
            bool toneFiltersPrepared = false;
            std::array<SmoothStereoBiquad, 3> toneEqFilter {};
            std::array<double, 3> toneRmsAcc {};
            std::array<float, 3> toneEnvDb {};
            int toneRmsCount = 0;

            // De-click lookahead ring state
            std::array<float, kDeclickRingSize> declickRawL {}, declickRawR {};
            std::array<float, kDeclickRingSize> declickWorkL {}, declickWorkR {};
            int declickWritePos = 0;
            int declickFilled = 0;
            int declickCooldown = 0;
            bool lastRepairActive = false;

            // Lock-free telemetry ring & atomics
            std::array<float, kTelemetryRingSize> ringL {}, ringR {};
            std::atomic<std::uint64_t> ringWriteHead { 0u };
            std::atomic<std::uint64_t> processCounterAtomic { 0u };
            std::atomic<double> activeSampleRate { 48000.0 };
            std::array<std::atomic<float>, deEsser::numFocusBands> bandRedAtomics {};
            std::array<std::atomic<float>, 3> toneEqAtomics {};
            mutable std::atomic<std::uint32_t> repairCountAtomic { 0u };
            mutable std::atomic<int> monitorModeAtomic { 0 };
        };

        void computeWindowPowerFft8192 (const float* inL, const float* inR, int totalSamples, int start,
                                        std::array<float, deEsser::fftSize / 2>& outPower)
        {
            constexpr int F = deEsser::fftSize;
            outPower.fill (0.0f);
            if (inL == nullptr || inR == nullptr || totalSamples <= 0)
                return;

            // Static precomputed Hann window, twiddle tables, and bit-reversal indices (thread-safe C++20 init)
            struct FftTables
            {
                std::array<float, F> win {};
                std::array<float, F> cosTbl {};
                std::array<float, F> sinTbl {};
                std::array<int, F> rev {};
                FftTables()
                {
                    constexpr double tau = 2.0 * std::numbers::pi;
                    for (int i = 0; i < F; ++i)
                    {
                        const double angle = tau * static_cast<double> (i) / static_cast<double> (F);
                        win[static_cast<size_t> (i)] = static_cast<float> (0.5 - 0.5 * std::cos (angle));
                        cosTbl[static_cast<size_t> (i)] = static_cast<float> (std::cos (angle));
                        sinTbl[static_cast<size_t> (i)] = static_cast<float> (-std::sin (angle));
                        int r = 0;
                        int v = i;
                        for (int q = 1; q < F; q <<= 1)
                        {
                            r = (r << 1) | (v & 1);
                            v >>= 1;
                        }
                        rev[static_cast<size_t> (i)] = r;
                    }
                }
            };
            static const FftTables tbl;

            std::vector<float> re (static_cast<size_t> (F), 0.0f);
            std::vector<float> im (static_cast<size_t> (F), 0.0f);
            const int safeStart = std::clamp (start, 0, std::max (0, totalSamples - F));
            const float normScale = 8.0f / (static_cast<float> (F) * static_cast<float> (F));

            const float* chans[2] = { inL, inR };
            for (int ch = 0; ch < 2; ++ch)
            {
                const float* src = chans[ch];
                std::fill (re.begin(), re.end(), 0.0f);
                std::fill (im.begin(), im.end(), 0.0f);
                for (int i = 0; i < F; ++i)
                {
                    const int sIdx = safeStart + i;
                    const float sampleVal = (sIdx >= 0 && sIdx < totalSamples && std::isfinite (src[sIdx])) ? src[sIdx] : 0.0f;
                    re[static_cast<size_t> (tbl.rev[static_cast<size_t> (i)])] = tbl.win[static_cast<size_t> (i)] * sampleVal;
                }
                for (int h = 1; h < F; h <<= 1)
                {
                    const int stride = F / (2 * h);
                    for (int blockStart = 0; blockStart < F; blockStart += 2 * h)
                    {
                        for (int i = blockStart, k = 0; i < blockStart + h; ++i, k += stride)
                        {
                            const int j = i + h;
                            const float wr = tbl.cosTbl[static_cast<size_t> (k)];
                            const float wi = tbl.sinTbl[static_cast<size_t> (k)];
                            const float rVal = re[static_cast<size_t> (j)] * wr - im[static_cast<size_t> (j)] * wi;
                            const float iVal = im[static_cast<size_t> (j)] * wr + re[static_cast<size_t> (j)] * wi;
                            re[static_cast<size_t> (j)] = re[static_cast<size_t> (i)] - rVal;
                            im[static_cast<size_t> (j)] = im[static_cast<size_t> (i)] - iVal;
                            re[static_cast<size_t> (i)] += rVal;
                            im[static_cast<size_t> (i)] += iVal;
                        }
                    }
                }
                for (int i = 0; i < F / 2; ++i)
                {
                    const auto u = static_cast<size_t> (i);
                    outPower[u] += (re[u] * re[u] + im[u] * im[u]) * normScale;
                }
            }
        }
    }

    namespace deEsser
    {
        const std::vector<ParamSpec>& specs() { return deEsserSpecs; }
        std::unique_ptr<Effect> create() { return std::make_unique<DeEsserV51>(); }

        bool readTelemetry (const Effect& fx, TelemetrySnapshot& out) noexcept
        {
            if (fx.type() != EffectType::deEsser)
                return false;
            const auto* de = dynamic_cast<const DeEsserV51*> (&fx);
            if (de == nullptr)
                return false;
            de->readTelemetrySnapshot (out);
            return true;
        }

        int copyRecentStereoInput (const Effect& fx, float* dstL, float* dstR, int maxSamples, double& outSampleRate) noexcept
        {
            if (fx.type() != EffectType::deEsser)
                return 0;
            const auto* de = dynamic_cast<const DeEsserV51*> (&fx);
            if (de == nullptr)
                return 0;
            return de->copyRecentStereo (dstL, dstR, maxSamples, outSampleRate);
        }

        void setMonitorMode (const Effect& fx, MonitorMode mode) noexcept
        {
            if (fx.type() != EffectType::deEsser)
                return;
            if (const auto* de = dynamic_cast<const DeEsserV51*> (&fx))
                de->setMonitorModeAtomic (mode);
        }

        MonitorMode monitorMode (const Effect& fx) noexcept
        {
            if (fx.type() != EffectType::deEsser)
                return MonitorMode::none;
            if (const auto* de = dynamic_cast<const DeEsserV51*> (&fx))
                return de->getMonitorModeAtomic();
            return MonitorMode::none;
        }

        void resetRepairCount (const Effect& fx) noexcept
        {
            if (fx.type() != EffectType::deEsser)
                return;
            if (const auto* de = dynamic_cast<const DeEsserV51*> (&fx))
                de->resetRepairCountAtomic();
        }

        void computeSpectrum281 (const float* inL, const float* inR, int numSamples, double sampleRate,
                                 std::array<float, spectrumBandCount>& outDb)
        {
            outDb.fill (-90.0f);
            if (inL == nullptr || inR == nullptr || numSamples <= 0)
                return;
            const double safeSr = std::max (8000.0, sampleRate);
            const int start = std::max (0, numSamples - fftSize);
            std::array<float, fftSize / 2> pwr {};
            computeWindowPowerFft8192 (inL, inR, numSamples, start, pwr);

            std::array<float, spectrumBandCount> raw {};
            for (int i = 0; i < spectrumBandCount; ++i)
            {
                const double fBin = 20.0 * std::pow (1000.0, static_cast<double> (i) / 280.0) * static_cast<double> (fftSize) / safeSr;
                const int lo = std::clamp (static_cast<int> (std::lround (fBin * 0.9875)), 1, fftSize / 2 - 1);
                const int hi = std::clamp (static_cast<int> (std::lround (fBin * 1.0125)), lo, fftSize / 2 - 1);
                float z = 0.0f;
                for (int k = lo; k <= hi; ++k)
                    z = std::max (z, pwr[static_cast<size_t> (k)]);
                raw[static_cast<size_t> (i)] = std::max (-90.0f, 10.0f * std::log10 (z + 1.0e-12f));
            }
            for (int i = 0; i < spectrumBandCount; ++i)
            {
                const float x = raw[static_cast<size_t> (i)];
                const float prev = raw[static_cast<size_t> (std::max (0, i - 1))];
                const float next = raw[static_cast<size_t> (std::min (spectrumBandCount - 1, i + 1))];
                outDb[static_cast<size_t> (i)] = std::max (x, 0.25f * (2.0f * x + prev + next));
            }
        }

        LearnResult runLearnAnalysis (const float* inL, const float* inR, int numSamples, double sampleRate)
        {
            LearnResult res {};
            if (inL == nullptr || inR == nullptr || numSamples < fftSize)
                return res;
            const double safeSr = std::max (8000.0, sampleRate);

            const int numWindows = std::clamp (static_cast<int> (2 * numSamples / fftSize), 1, 36);
            std::array<double, spectrumBandCount> total {};
            double loud = -120.0;
            int hits = 0;

            std::array<float, fftSize / 2> pwr {};
            std::array<float, spectrumBandCount> raw {};
            std::array<float, spectrumBandCount> ar {};

            for (int w = 0; w < numWindows; ++w)
            {
                const int start = (numWindows > 1)
                    ? static_cast<int> (std::lround (static_cast<double> (numSamples - fftSize) * static_cast<double> (w) / static_cast<double> (numWindows - 1)))
                    : 0;
                computeWindowPowerFft8192 (inL, inR, numSamples, start, pwr);
                for (int i = 0; i < spectrumBandCount; ++i)
                {
                    const double fBin = 20.0 * std::pow (1000.0, static_cast<double> (i) / 280.0) * static_cast<double> (fftSize) / safeSr;
                    const int lo = std::clamp (static_cast<int> (std::lround (fBin * 0.9875)), 1, fftSize / 2 - 1);
                    const int hi = std::clamp (static_cast<int> (std::lround (fBin * 1.0125)), lo, fftSize / 2 - 1);
                    float z = 0.0f;
                    for (int k = lo; k <= hi; ++k)
                        z = std::max (z, pwr[static_cast<size_t> (k)]);
                    raw[static_cast<size_t> (i)] = std::max (-90.0f, 10.0f * std::log10 (z + 1.0e-12f));
                }
                for (int i = 0; i < spectrumBandCount; ++i)
                {
                    const float x = raw[static_cast<size_t> (i)];
                    const float prev = raw[static_cast<size_t> (std::max (0, i - 1))];
                    const float next = raw[static_cast<size_t> (std::min (spectrumBandCount - 1, i + 1))];
                    ar[static_cast<size_t> (i)] = std::max (x, 0.25f * (2.0f * x + prev + next));
                }

                float hfPeak = -120.0f;
                for (int k = 187; k < 267; ++k)
                    hfPeak = std::max (hfPeak, ar[static_cast<size_t> (k)]);
                float voicedPeak = -120.0f;
                for (int k = 60; k < 180; ++k)
                    voicedPeak = std::max (voicedPeak, ar[static_cast<size_t> (k)]);

                if (hfPeak < -70.0f || hfPeak < voicedPeak - 14.0f)
                    continue;
                ++hits;
                loud = std::max (loud, static_cast<double> (hfPeak));
                for (int k = 175; k < 270; ++k)
                    total[static_cast<size_t> (k)] += std::pow (10.0, (static_cast<double> (ar[static_cast<size_t> (k)]) - static_cast<double> (hfPeak)) / 10.0);
            }

            if (hits == 0)
                return res;

            auto bandFreq = [] (int k) noexcept -> double
            {
                return 20.0 * std::pow (1000.0, static_cast<double> (k) / 280.0);
            };

            std::vector<int> peaks;
            for (int i = 187; i <= 269; ++i)
            {
                const auto u = static_cast<size_t> (i);
                if (total[u] > 0.0 && total[u] >= total[u - 1] && total[u] > total[u + 1])
                    peaks.push_back (i);
            }
            if (peaks.empty())
                return res;

            std::sort (peaks.begin(), peaks.end(), [&total] (int a, int b)
            {
                return total[static_cast<size_t> (a)] > total[static_cast<size_t> (b)];
            });

            std::vector<int> selected;
            const double strongest = total[static_cast<size_t> (peaks.front())];
            for (int idx : peaks)
            {
                if (selected.size() >= static_cast<size_t> (numFocusBands) || total[static_cast<size_t> (idx)] < strongest * 0.006)
                    break;
                bool separated = true;
                for (int prev : selected)
                    if (std::abs (idx - prev) < 11)
                        separated = false;
                if (separated)
                    selected.push_back (idx);
            }
            if (selected.empty())
                return res;

            const double peakHz = bandFreq (selected.front());
            res.found = true;
            res.detectorFreqHz = std::clamp (static_cast<float> (std::round (peakHz * 0.82 / 10.0) * 10.0), 2000.0f, 12000.0f);
            res.thresholdDb = std::clamp (static_cast<float> (std::round (loud - 2.0)), -52.0f, -14.0f);
            res.bandCount = static_cast<int> (selected.size());

            std::sort (selected.begin(), selected.end());
            for (int i = 0; i < numFocusBands; ++i)
            {
                const auto u = static_cast<size_t> (i);
                const bool activeBand = i < static_cast<int> (selected.size());
                res.bandOn[u] = activeBand;
                if (! activeBand)
                    continue;
                const int bin = selected[u];
                res.bandFreqHz[u] = std::clamp (static_cast<float> (std::round (bandFreq (bin) / 10.0) * 10.0),
                                                1000.0f, static_cast<float> (std::min (16000.0, safeSr * 0.45)));
                const double ratio = std::clamp (total[static_cast<size_t> (bin)] / std::max (1.0e-12, strongest), 0.0, 1.0);
                res.bandDepthDb[u] = -static_cast<float> (std::round ((1.75 + 4.5 * std::sqrt (ratio)) * 100.0) / 100.0);
                res.bandQ[u] = 4.0f;
                res.bandShape[u] = 0; // Bell
            }
            return res;
        }

        double computeSibilanceResponseDb (double freqHz,
                                           double sampleRate,
                                           const std::array<float, paramCount>& paramValues,
                                           float gainReductionDb,
                                           const std::array<float, numFocusBands>& bandReductionDb,
                                           bool active) noexcept
        {
            if (! active || paramValues[essIndex] < 0.5f)
                return 0.0;
            const double safeSr = std::max (8000.0, sampleRate);
            const bool wide = paramValues[wideIndex] >= 0.5f;
            const bool focus = ! wide && paramValues[focusIndex] >= 0.5f;
            if (focus)
            {
                double sumDb = 0.0;
                for (int j = 0; j < numFocusBands; ++j)
                {
                    if (paramValues[static_cast<size_t> (bandOnIndex (j))] < 0.5f)
                        continue;
                    const float cutDb = bandReductionDb[static_cast<size_t> (j)];
                    if (std::abs (cutDb) < 1.0e-4f)
                        continue;
                    const int sh = std::clamp (static_cast<int> (std::lround (paramValues[static_cast<size_t> (bandShapeIndex (j))])), 0, 2);
                    const int bKind = (sh == 0) ? 3 : (sh == 1 ? 2 : 4);
                    const double bq = (sh == 0) ? static_cast<double> (paramValues[static_cast<size_t> (bandQIndex (j))]) : 0.7071;
                    const auto co = makeDeEsserCoeffs (bKind, safeSr, paramValues[static_cast<size_t> (bandHzIndex (j))], cutDb, bq);
                    sumDb += evalBiquadMagDb (co, safeSr, freqHz);
                }
                return sumDb;
            }
            if (wide)
                return static_cast<double> (gainReductionDb);

            // Highs mode: LR4 split response matching HTML response()
            const double fc = std::clamp (static_cast<double> (paramValues[freqIndex]), 2000.0, safeSr * 0.4);
            const double f = std::clamp (freqHz, 10.0, safeSr * 0.49);
            const double g = std::pow (10.0, static_cast<double> (gainReductionDb) / 20.0);
            const double ratio = std::tan (std::numbers::pi * fc / safeSr) / std::max (1.0e-8, std::tan (std::numbers::pi * f / safeSr));
            const double r4 = ratio * ratio * ratio * ratio;
            const double mag = 1.0 + (g - 1.0) / (1.0 + r4);
            return mag > 1.0e-6 ? 20.0 * std::log10 (mag) : -120.0;
        }

        double computeToneResponseDb (double freqHz,
                                      double sampleRate,
                                      bool toneOn,
                                      bool listenOn,
                                      const std::array<float, 3>& toneEqDb,
                                      bool active) noexcept
        {
            if (! active || ! toneOn || listenOn)
                return 0.0;
            const double safeSr = std::max (8000.0, sampleRate);
            constexpr std::array<double, 3> toneFreqs { 260.0, 1400.0, 4600.0 };
            constexpr std::array<double, 3> toneQs    { 0.707, 0.68, 0.707 };
            constexpr std::array<int, 3>    toneKinds { 2, 3, 4 };
            double sumDb = 0.0;
            for (int j = 0; j < 3; ++j)
            {
                const auto u = static_cast<size_t> (j);
                if (std::abs (toneEqDb[u]) < 1.0e-4f)
                    continue;
                const auto co = makeDeEsserCoeffs (toneKinds[u], safeSr, toneFreqs[u], toneEqDb[u], toneQs[u]);
                sumDb += evalBiquadMagDb (co, safeSr, freqHz);
            }
            return sumDb;
        }

        std::array<float, 3> toneProfileTargets (int profileIdx) noexcept
        {
            return kToneProfileTargets[static_cast<size_t> (std::clamp (profileIdx, 0, 7))];
        }

        const char* toneProfileName (int profileIdx) noexcept
        {
            return kToneProfileNames[static_cast<size_t> (std::clamp (profileIdx, 0, 7))];
        }
    }
}
