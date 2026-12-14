#include <ms/dsp/Space.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace ms::dsp
{
    namespace
    {
        using detail::Biquad;
        using detail::Glide;

        float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

        float timeCoef (float timeMs, double sampleRate) noexcept
        {
            const auto samples = std::max (1.0, static_cast<double> (timeMs) * 0.001 * sampleRate);
            return static_cast<float> (1.0 - std::exp (-1.0 / samples));
        }

        /** Ring buffer with linear-interpolated fractional reads; read (d) is the sample pushed d samples ago. */
        struct Line
        {
            std::vector<float> data;
            int write = 0;

            void allocate (int samples) { data.assign (static_cast<size_t> (std::max (8, samples)), 0.0f); write = 0; }
            void clear() noexcept { std::fill (data.begin(), data.end(), 0.0f); write = 0; }
            void push (float x) noexcept
            {
                data[static_cast<size_t> (write)] = x;
                if (++write >= static_cast<int> (data.size())) write = 0;
            }
            [[nodiscard]] float read (double delay) const noexcept
            {
                const auto size = static_cast<int> (data.size());
                delay = std::clamp (delay, 1.0, static_cast<double> (size - 2));
                const auto whole = static_cast<int> (delay);
                const auto frac = static_cast<float> (delay - whole);
                auto i0 = write - whole;     if (i0 < 0) i0 += size;
                auto i1 = i0 - 1;            if (i1 < 0) i1 += size;
                const auto a = data[static_cast<size_t> (i0)], b = data[static_cast<size_t> (i1)];
                return a + (b - a) * frac;
            }
        };

        /** Schroeder allpass on a fixed delay. */
        struct Allpass
        {
            Line line;
            double delay = 1.0;
            float run (float x, float g) noexcept
            {
                const auto d = line.read (delay);
                const auto v = x + g * d;
                line.push (v);
                return d - g * v;
            }
        };

        /** Lowers the effect while its key is loud: depth dB at full key level, smooth attack and release. */
        struct Ducker
        {
            float env = 0.0f;
            float gainDb (float key, float depthDb, float attack, float release) noexcept
            {
                env += (key - env) * (key > env ? attack : release);
                if (depthDb >= -0.01f)
                    return 0.0f;
                // Starts at -40 dBFS and reaches the full depth at -16 dBFS.
                const auto level = 20.0f * std::log10 (std::max (env, 1.0e-6f));
                return depthDb * std::clamp ((level + 40.0f) / 24.0f, 0.0f, 1.0f);
            }
        };

        void setReturnFilters (std::array<Biquad, 2>& low, std::array<Biquad, 2>& high, double sr, float lowCut, float highCut) noexcept
        {
            for (auto& b : low)
                b.highPass (sr, std::clamp<double> (lowCut, 10.0, sr * 0.45), 0.7071);
            for (auto& b : high)
                b.lowPass (sr, std::clamp<double> (highCut, 200.0, sr * 0.45), 0.7071);
        }

        using P = ParamSpec;

        // ---------------------------------------------------------------------------------- space
        const std::vector<ParamSpec> spaceSpecs {
            P { "type",       "Type",       "",   0.0f, 5.0f, 3.0f, false, false, "Room|Chamber|Plate|Hall|Spring|Ambience" },
            P { "preDelay",   "Pre-delay",  "ms", 0.0f, 250.0f, 20.0f },
            P { "decay",      "Decay",      "s",  0.1f, 12.0f, 1.8f, true },
            P { "damping",    "Damping",    "Hz", 1000.0f, 16000.0f, 6000.0f, true },    // highs fade faster above this
            P { "modulation", "Movement",   "%",  0.0f, 1.0f, 0.2f },
            P { "width",      "Width",      "%",  0.0f, 1.0f, 1.0f },
            P { "lowCut",     "Low cut",    "Hz", 20.0f, 1000.0f, 20.0f, true },
            P { "highCut",    "High cut",   "Hz", 1000.0f, 20000.0f, 20000.0f, true },
            P { "duck",       "Duck",       "dB", -24.0f, 0.0f, 0.0f },                  // lower the reverb while the dry part plays
            P { "mix",        "Mix",        "%",  0.0f, 1.0f, 0.25f } };

        /** What sets one kind of space apart. Times in ms at the 1.0 size. */
        struct KindShape
        {
            float size;        ///< scales the eight feedback lines
            float diffusion;   ///< input allpass strength
            float early;       ///< early reflection level
            float earlySpread; ///< scales the early taps
            bool dispersive;   ///< spring chirp
        };

        constexpr std::array<KindShape, 6> kindShapes { {
            { 0.45f, 0.62f, 0.55f, 0.5f, false },   // room
            { 0.70f, 0.68f, 0.40f, 0.8f, false },   // chamber
            { 0.55f, 0.78f, 0.00f, 1.0f, false },   // plate: dense at once, no separate reflections
            { 1.35f, 0.70f, 0.28f, 1.6f, false },   // hall
            { 0.40f, 0.45f, 0.00f, 1.0f, true },    // spring
            { 0.28f, 0.55f, 0.80f, 0.35f, false },  // ambience: mostly early sound
        } };

        constexpr int lines = 8;
        constexpr std::array<float, lines> lineMs { 29.7f, 37.1f, 41.1f, 43.7f, 53.0f, 59.9f, 67.7f, 73.1f };
        constexpr std::array<float, 4> diffuserMs { 4.77f, 3.59f, 12.73f, 9.31f };
        constexpr std::array<float, 8> earlyMs { 7.1f, 11.3f, 16.9f, 21.7f, 27.3f, 33.1f, 41.9f, 49.3f };
        constexpr std::array<float, 8> earlyGain { 0.85f, 0.75f, 0.66f, 0.58f, 0.5f, 0.42f, 0.35f, 0.28f };

        /** An 8-line feedback delay network with Householder mixing, damped lines, two slowly moving
            lines, input diffusion and a tapped early-reflection line. */
        class Space final : public Effect
        {
        public:
            Space() : Effect (EffectType::spaceReverb) {}

            void prepare (double sr, int) override
            {
                sampleRate = sr;
                preDelay.allocate (static_cast<int> (0.26 * sr));
                early.allocate (static_cast<int> (0.1 * sr));
                for (auto& l : fdn) l.allocate (static_cast<int> (0.13 * sr));
                for (auto& side : diffusers)
                    for (auto& d : side) d.line.allocate (static_cast<int> (0.03 * sr));
                // Scale spring dispersion delays with sample rate (ADR-0127, audit M10).
                const auto chirpCap = static_cast<int> (std::ceil (4.0 * sr / 48000.0)) + 8;
                for (auto& d : chirp) d.line.allocate (chirpCap);
                mixGlide.prepare (sr);
                widthGlide.prepare (sr);
                cachedLow = cachedHigh = cachedDamping = -1.0f;
                cachedType = -1;
                reset();
            }

            void reset() noexcept override
            {
                preDelay.clear();
                early.clear();
                for (auto& l : fdn) l.clear();
                for (auto& side : diffusers)
                    for (auto& d : side) d.line.clear();
                for (auto& d : chirp) d.line.clear();
                for (auto& b : lowCut) b.clear();
                for (auto& b : highCut) b.clear();
                damp.fill (0.0f);
                ducker = {};
                mixGlide.reset();
                widthGlide.reset();
                phase = 0.0;
            }

            void process (float* l, float* r, int n, const float* scL, const float* scR, double) noexcept override
            {
                const auto type = std::clamp (static_cast<int> (std::lround (param (space::typeIndex))), 0, 5);
                const auto& shape = kindShapes[static_cast<size_t> (type)];
                if (type != cachedType)
                {
                    cachedType = type;
                    for (size_t i = 0; i < lines; ++i)
                        lineSamples[i] = lineMs[i] * shape.size * 0.001 * sampleRate;
                    for (size_t s = 0; s < 2; ++s)
                        for (size_t i = 0; i < diffuserMs.size(); ++i)
                            diffusers[s][i].delay = diffuserMs[i] * (s == 0 ? 1.0 : 1.07) * 0.001 * sampleRate;
                    const auto rateScale = sampleRate / 48000.0;
                    for (size_t i = 0; i < chirp.size(); ++i)
                        chirp[i].delay = (1.0 + static_cast<double> (i % 3)) * rateScale;
                }
                const auto damping = param (space::dampingIndex);
                if (damping != cachedDamping)
                {
                    cachedDamping = damping;
                    dampCoef = 1.0f - std::exp (-2.0f * std::numbers::pi_v<float> * std::min (damping, static_cast<float> (sampleRate) * 0.45f)
                                                / static_cast<float> (sampleRate));
                }
                const auto lowHz = param (space::lowCutIndex), highHz = param (space::highCutIndex);
                if (lowHz != cachedLow || highHz != cachedHigh)
                {
                    cachedLow = lowHz;
                    cachedHigh = highHz;
                    setReturnFilters (lowCut, highCut, sampleRate, lowHz, highHz);
                }
                const bool filterLow = lowHz > 20.5f, filterHigh = highHz < 19900.0f;

                const auto decay = std::max (0.1f, param (space::decayIndex));
                std::array<float, lines> feedback {};
                for (size_t i = 0; i < lines; ++i)
                    feedback[i] = std::pow (10.0f, -3.0f * static_cast<float> (lineSamples[i] / sampleRate) / decay);

                const auto pre = std::max (1.0, static_cast<double> (param (space::preDelayIndex)) * 0.001 * sampleRate);
                const auto widthTarget = std::clamp (param (space::widthIndex), 0.0f, 1.0f);
                const auto mixTarget = std::clamp (param (space::mixIndex), 0.0f, 1.0f);
                const auto movement = std::clamp (param (space::modulationIndex), 0.0f, 1.0f);
                const auto depth = movement * 0.0004 * sampleRate;   // up to 0.4 ms of line movement
                const auto phaseStep = 2.0 * std::numbers::pi * (0.3 + 0.9 * movement) / sampleRate;
                const auto diffusion = shape.diffusion;
                const auto duckDb = std::min (0.0f, param (space::duckIndex));
                const auto duckAttack = timeCoef (10.0f, sampleRate), duckRelease = timeCoef (250.0f, sampleRate);
                float deepest = 0.0f;

                for (int i = 0; i < n; ++i)
                {
                    const auto width = widthGlide.next (widthTarget);
                    const auto mix = mixGlide.next (mixTarget);
                    const auto dryL = l[i], dryR = r[i];
                    preDelay.push (0.5f * (dryL + dryR));
                    const auto in = preDelay.read (pre);

                    // Early reflections: taps alternate left and right.
                    early.push (in);
                    float erL = 0.0f, erR = 0.0f;
                    if (shape.early > 0.0f)
                        for (size_t t = 0; t < earlyMs.size(); ++t)
                        {
                            const auto tap = early.read (earlyMs[t] * shape.earlySpread * 0.001 * sampleRate) * earlyGain[t];
                            (t % 2 == 0 ? erL : erR) += tap;
                        }

                    // Diffuse the input, a slightly different chain per side.
                    auto dl = in, dr = in;
                    for (auto& d : diffusers[0]) dl = d.run (dl, diffusion);
                    for (auto& d : diffusers[1]) dr = d.run (dr, diffusion);
                    if (shape.dispersive)
                        for (size_t c = 0; c < chirp.size(); ++c)
                            (c % 2 == 0 ? dl : dr) = chirp[c].run (c % 2 == 0 ? dl : dr, 0.62f);

                    phase += phaseStep;
                    if (phase > 2.0 * std::numbers::pi)
                        phase -= 2.0 * std::numbers::pi;
                    const auto wobbleA = depth * std::sin (phase), wobbleB = depth * std::cos (phase * 0.73);

                    std::array<float, lines> out {};
                    float sum = 0.0f;
                    for (size_t k = 0; k < lines; ++k)
                    {
                        auto d = lineSamples[k];
                        if (k == 2) d += wobbleA;
                        if (k == 5) d += wobbleB;
                        auto v = fdn[k].read (d);
                        damp[k] += (v - damp[k]) * dampCoef;   // one-pole low-pass in the loop
                        out[k] = damp[k] * feedback[k];
                        sum += out[k];
                    }
                    const auto house = sum * (2.0f / lines);
                    for (size_t k = 0; k < lines; ++k)
                        fdn[k].push (out[k] - house + (k % 2 == 0 ? dl : dr) * 0.5f);

                    auto wetL = 0.35f * (out[0] - out[2] + out[4] + out[6] - out[1] * 0.5f) + shape.early * erL;
                    auto wetR = 0.35f * (out[1] - out[3] + out[5] + out[7] - out[6] * 0.5f) + shape.early * erR;

                    // Width on the wet signal only.
                    const auto mid = 0.5f * (wetL + wetR), side = 0.5f * (wetL - wetR) * width;
                    wetL = mid + side;
                    wetR = mid - side;
                    if (filterLow) { wetL = lowCut[0].run (wetL); wetR = lowCut[1].run (wetR); }
                    if (filterHigh) { wetL = highCut[0].run (wetL); wetR = highCut[1].run (wetR); }

                    const auto key = std::max (std::fabs (scL != nullptr ? scL[i] : dryL), std::fabs (scR != nullptr ? scR[i] : dryR));
                    const auto duck = ducker.gainDb (key, duckDb, duckAttack, duckRelease);
                    const auto g = duck < 0.0f ? dbToGain (duck) : 1.0f;
                    deepest = std::min (deepest, duck);

                    l[i] = dryL * (1.0f - mix) + wetL * g * mix;
                    r[i] = dryR * (1.0f - mix) + wetR * g * mix;
                }
                reduction.store (deepest, std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0, phase = 0.0;
            Line preDelay, early;
            std::array<Line, lines> fdn;
            std::array<double, lines> lineSamples {};
            std::array<float, lines> damp {};
            std::array<std::array<Allpass, 4>, 2> diffusers;
            std::array<Allpass, 12> chirp;
            std::array<Biquad, 2> lowCut {}, highCut {};
            Ducker ducker;
            Glide mixGlide {}, widthGlide {};
            float dampCoef = 0.5f, cachedLow = -1.0f, cachedHigh = -1.0f, cachedDamping = -1.0f;
            int cachedType = -1;
        };

        // ---------------------------------------------------------------------------------- echo
        const std::vector<ParamSpec> echoSpecs {
            P { "mode",        "Mode",        "",      0.0f, 3.0f, 1.0f, false, false, "Mono|Stereo|Ping-pong|Doubler" },
            P { "character",   "Character",   "",      0.0f, 3.0f, 0.0f, false, false, "Digital|Analog|Tape|Lo-fi" },
            P { "sync",        "Sync",        "",      0.0f, 1.0f, 1.0f, false, true },
            P { "beatsLeft",   "Time L",      "beats", 0.0625f, 2.0f, 0.5f, true },
            P { "beatsRight",  "Time R",      "beats", 0.0625f, 2.0f, 0.5f, true },
            P { "offsetRight", "R offset",    "ms",    -50.0f, 50.0f, 0.0f },               // pushes the right side off the grid
            P { "msLeft",      "Free L",      "ms",    1.0f, 2000.0f, 250.0f, true },
            P { "msRight",     "Free R",      "ms",    1.0f, 2000.0f, 250.0f, true },
            P { "feedback",    "Feedback",    "%",     0.0f, 0.95f, 0.3f },
            P { "saturation",  "Drive",       "%",     0.0f, 1.0f, 0.0f },
            P { "modulation",  "Wobble",      "%",     0.0f, 1.0f, 0.1f },
            P { "detune",      "Detune",      "ct",    0.0f, 25.0f, 6.0f },                 // Doubler: left down, right up
            P { "width",       "Width",       "%",     0.0f, 1.0f, 1.0f },
            P { "lowCut",      "Low cut",     "Hz",    20.0f, 1000.0f, 20.0f, true },
            P { "highCut",     "High cut",    "Hz",    1000.0f, 20000.0f, 20000.0f, true },
            P { "duck",        "Duck",        "dB",    -24.0f, 0.0f, 0.0f },
            P { "mix",         "Mix",         "%",     0.0f, 1.0f, 0.25f } };

        /** A small pitch shifter: two taps sweep through a short window half a cycle apart and cross-fade,
            so the doubled voice sits a few cents off without a Doppler swoop. */
        struct Shifter
        {
            double first = 0.0, second = 0.0;
            float gainFirst = 0.0f, gainSecond = 0.0f;

            void advance (double ratio, double window) noexcept
            {
                first += 1.0 - ratio;
                if (first >= window) first -= window;
                if (first < 0.0) first += window;
                second = first + window * 0.5;
                if (second >= window) second -= window;
                const auto a = static_cast<float> (std::sin (std::numbers::pi * first / window));
                const auto b = static_cast<float> (std::sin (std::numbers::pi * second / window));
                gainFirst = a * a;
                gainSecond = b * b;
            }
        };

        class Echo final : public Effect
        {
        public:
            Echo() : Effect (EffectType::echoDelay) {}

            void prepare (double sr, int) override
            {
                sampleRate = sr;
                for (auto& d : delay) d.allocate (static_cast<int> (6.6 * sr));   // 2 beats at 20 bpm plus offset
                dcCoef = static_cast<float> (std::exp (-2.0 * std::numbers::pi * 5.0 / std::max (1.0, sr)));
                mixGlide.prepare (sr);
                widthGlide.prepare (sr);
                fbGlide.prepare (sr);
                driveGlide.prepare (sr);
                cachedLow = cachedHigh = -1.0f;
                reset();
            }

            void reset() noexcept override
            {
                for (auto& d : delay) d.clear();
                for (auto& b : loopLow) b.clear();
                for (auto& b : loopHigh) b.clear();
                for (auto& b : retLow) b.clear();
                for (auto& b : retHigh) b.clear();
                dcIn.fill (0.0f);
                dcOut.fill (0.0f);
                mixGlide.reset();
                widthGlide.reset();
                fbGlide.reset();
                driveGlide.reset();
                smoothed = { -1.0, -1.0 };
                ducker = {};
                shifters = {};
                wow = flutter = 0.0;
                hold = { 0.0f, 0.0f };
                holdCount = 0;
            }

            void process (float* l, float* r, int n, const float* scL, const float* scR, double bpm) noexcept override
            {
                std::array<float, 17> values {};
                for (size_t k = 0; k < values.size(); ++k)
                    values[k] = param (static_cast<int> (k));
                const auto t = echo::times (values.data(), values.size(), bpm);
                const auto maxDelay = static_cast<double> (delay[0].data.size() - 4);
                const std::array<double, 2> target { std::clamp (t.left * sampleRate, 1.0, maxDelay),
                                                     std::clamp (t.right * sampleRate, 1.0, maxDelay) };
                for (size_t s = 0; s < 2; ++s)
                    if (smoothed[s] < 0.0) smoothed[s] = target[s];

                const auto mode = static_cast<echo::Mode> (std::clamp (static_cast<int> (std::lround (values[echo::modeIndex])), 0, 3));
                const auto character = static_cast<echo::Character> (std::clamp (static_cast<int> (std::lround (values[echo::characterIndex])), 0, 3));
                const auto feedbackTarget = mode == echo::Mode::doubler ? 0.0f : std::clamp (values[echo::feedbackIndex], 0.0f, 0.95f);
                const auto driveTarget = std::clamp (values[echo::saturationIndex], 0.0f, 1.0f);
                const auto wobble = std::clamp (values[echo::modulationIndex], 0.0f, 1.0f);
                const auto widthTarget = std::clamp (values[echo::widthIndex], 0.0f, 1.0f);
                const auto mixTarget = std::clamp (values[echo::mixIndex], 0.0f, 1.0f);
                const auto duckDb = std::min (0.0f, values[echo::duckIndex]);
                const auto lowHz = values[echo::lowCutIndex], highHz = values[echo::highCutIndex];
                if (lowHz != cachedLow || highHz != cachedHigh)
                {
                    cachedLow = lowHz;
                    cachedHigh = highHz;
                    setReturnFilters (loopLow, loopHigh, sampleRate, lowHz, highHz);
                    setReturnFilters (retLow, retHigh, sampleRate, lowHz, highHz);
                }
                const bool filterLow = lowHz > 20.5f, filterHigh = highHz < 19900.0f;
                const auto glide = 1.0 - std::exp (-1.0 / (0.05 * sampleRate));
                const auto duckAttack = timeCoef (10.0f, sampleRate), duckRelease = timeCoef (250.0f, sampleRate);

                // Character: how much the line wanders and how it is coloured.
                const bool tape = character == echo::Character::tape, loFi = character == echo::Character::loFi;
                const auto wowDepth = wobble * (tape ? 0.0025 : character == echo::Character::analog ? 0.0012 : 0.0005) * sampleRate;
                const auto flutterDepth = tape ? wobble * 0.00015 * sampleRate : 0.0;
                const auto wowStep = 2.0 * std::numbers::pi * 0.55 / sampleRate, flutterStep = 2.0 * std::numbers::pi * 6.3 / sampleRate;
                const auto driveScale = character == echo::Character::digital ? 0.5f : 1.0f;
                // Sample-rate-scaled Lo-fi hold (~12 kHz effective rate across 44.1..192 kHz, ADR-0127).
                const auto holdStride = static_cast<unsigned> (std::max (1, static_cast<int> (std::lround (sampleRate / 12000.0))));

                const auto cents = std::clamp (values[echo::detuneIndex], 0.0f, 25.0f);
                const std::array<double, 2> ratio { std::pow (2.0, -cents / 1200.0), std::pow (2.0, cents / 1200.0) };
                const auto window = 0.03 * sampleRate;
                float deepest = 0.0f;

                for (int i = 0; i < n; ++i)
                {
                    for (size_t s = 0; s < 2; ++s)
                        smoothed[s] += (target[s] - smoothed[s]) * glide;
                    const auto feedback = fbGlide.next (feedbackTarget);
                    const auto drive = driveGlide.next (driveTarget);
                    const auto width = widthGlide.next (widthTarget);
                    const auto mix = mixGlide.next (mixTarget);
                    const auto driveGain = 1.0f + 4.0f * drive * driveScale;
                    wow += wowStep;       if (wow > 2.0 * std::numbers::pi) wow -= 2.0 * std::numbers::pi;
                    flutter += flutterStep; if (flutter > 2.0 * std::numbers::pi) flutter -= 2.0 * std::numbers::pi;
                    const auto move = wowDepth * (1.0 + std::sin (wow)) + flutterDepth * std::sin (flutter);

                    const auto dryL = l[i], dryR = r[i];
                    std::array<float, 2> echoOut {};
                    if (mode == echo::Mode::doubler)
                    {
                        for (size_t s = 0; s < 2; ++s)
                        {
                            auto& shift = shifters[s];
                            shift.advance (ratio[s], window);
                            const auto base = smoothed[s] + move;
                            echoOut[s] = delay[s].read (base + shift.first) * shift.gainFirst + delay[s].read (base + shift.second) * shift.gainSecond;
                        }
                    }
                    else
                    {
                        const auto right = mode == echo::Mode::mono ? smoothed[0] : smoothed[1];
                        echoOut[0] = delay[0].read (smoothed[0] + move);
                        echoOut[1] = delay[1].read (right + move * 0.9);
                    }

                    // Colour inside the loop, so every repeat is darker, dirtier and wobblier than the last.
                    std::array<float, 2> loop = echoOut;
                    for (size_t s = 0; s < 2; ++s)
                    {
                        if (filterLow) loop[s] = loopLow[s].run (loop[s]);
                        if (filterHigh) loop[s] = loopHigh[s].run (loop[s]);
                        if (drive > 0.0f)
                            loop[s] = std::tanh (driveGain * loop[s]) / driveGain;
                        // 5 Hz 1-pole DC blocker prevents DC accumulation under high feedback/drive (ADR-0127).
                        const auto x = loop[s];
                        const auto y = x - dcIn[s] + dcCoef * dcOut[s];
                        dcIn[s] = x;
                        dcOut[s] = y;
                        loop[s] = y;
                    }
                    if (loFi)
                    {
                        // Hold every ~12 kHz step and keep 8 bits: a narrow, crunchy repeat.
                        if (holdCount++ % holdStride == 0)
                            for (size_t s = 0; s < 2; ++s)
                                hold[s] = std::round (loop[s] * 127.0f) / 127.0f;
                        loop = hold;
                    }

                    const auto monoIn = 0.5f * (dryL + dryR);
                    switch (mode)
                    {
                        case echo::Mode::mono:
                            delay[0].push (monoIn + loop[0] * feedback);
                            delay[1].push (monoIn + loop[0] * feedback);
                            echoOut[1] = echoOut[0];
                            break;
                        case echo::Mode::stereo:
                            delay[0].push (dryL + loop[0] * feedback);
                            delay[1].push (dryR + loop[1] * feedback);
                            break;
                        case echo::Mode::pingPong:
                            delay[0].push (monoIn + loop[1] * feedback);
                            delay[1].push (loop[0] * feedback);
                            break;
                        case echo::Mode::doubler:
                            delay[0].push (monoIn);
                            delay[1].push (monoIn);
                            break;
                    }

                    auto wetL = loFi ? loop[0] : echoOut[0], wetR = loFi ? (mode == echo::Mode::mono ? loop[0] : loop[1]) : echoOut[1];
                    if (filterLow) { wetL = retLow[0].run (wetL); wetR = retLow[1].run (wetR); }
                    if (filterHigh) { wetL = retHigh[0].run (wetL); wetR = retHigh[1].run (wetR); }
                    const auto mid = 0.5f * (wetL + wetR), side = 0.5f * (wetL - wetR) * width;
                    wetL = mid + side;
                    wetR = mid - side;

                    const auto key = std::max (std::fabs (scL != nullptr ? scL[i] : dryL), std::fabs (scR != nullptr ? scR[i] : dryR));
                    const auto duck = ducker.gainDb (key, duckDb, duckAttack, duckRelease);
                    const auto g = duck < 0.0f ? dbToGain (duck) : 1.0f;
                    deepest = std::min (deepest, duck);

                    l[i] = dryL * (1.0f - mix) + wetL * g * mix;
                    r[i] = dryR * (1.0f - mix) + wetR * g * mix;
                }
                reduction.store (deepest, std::memory_order_relaxed);
            }

        private:
            double sampleRate = 48000.0, wow = 0.0, flutter = 0.0;
            std::array<Line, 2> delay;
            std::array<double, 2> smoothed { -1.0, -1.0 };
            std::array<Biquad, 2> loopLow {}, loopHigh {}, retLow {}, retHigh {};
            std::array<float, 2> dcIn {}, dcOut {};
            float dcCoef = 0.99935f;
            std::array<Shifter, 2> shifters {};
            std::array<float, 2> hold {};
            unsigned holdCount = 0;
            Ducker ducker;
            Glide mixGlide {}, widthGlide {}, fbGlide {}, driveGlide {};
            float cachedLow = -1.0f, cachedHigh = -1.0f;
        };
    }

    namespace space
    {
        const std::vector<ParamSpec>& specs() { return spaceSpecs; }
        std::unique_ptr<Effect> create() { return std::make_unique<Space>(); }
    }

    namespace echo
    {
        Times times (const float* v, size_t count, double bpm) noexcept
        {
            auto at = [v, count] (int index) { return static_cast<size_t> (index) < count ? v[static_cast<size_t> (index)]
                                                                                         : echoSpecs[static_cast<size_t> (index)].defaultValue; };
            bpm = std::clamp (bpm, 20.0, 999.0);
            if (at (syncIndex) >= 0.5f)
            {
                const auto beat = 60.0 / bpm;
                const auto left = at (beatsLeftIndex) * beat;
                const auto right = std::max (0.001, at (beatsRightIndex) * beat + at (offsetRightIndex) * 0.001);
                return { left, right };
            }
            return { at (msLeftIndex) * 0.001, at (msRightIndex) * 0.001 };
        }

        const std::vector<ParamSpec>& specs() { return echoSpecs; }
        std::unique_ptr<Effect> create() { return std::make_unique<Echo>(); }
    }
}
