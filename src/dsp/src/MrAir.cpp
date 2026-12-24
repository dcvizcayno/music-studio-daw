#include <ms/dsp/MrAir.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace ms::dsp::mrAir
{
    namespace
    {
        constexpr double pi = std::numbers::pi;
        constexpr double dbToNeper = 0.11512925464970229;   // ln(10) / 20

        constexpr double bellHz = 3200.0, bellQ = 0.7;
        constexpr double shelfHz = 10000.0;

        // Hold-back: a band this far below the whole signal starts to ease the lift, over `kneeDb`.
        constexpr double presenceStartDb = -9.0, airStartDb = -12.0, kneeDb = 8.0;

        // Harmonic source and return. The source stops near 4.4 kHz, so its 2nd and 3rd harmonics end near 13 kHz.
        constexpr double sourceLowHz = 2500.0, sourceHighHz = 4400.0, returnHz = 5500.0;
        constexpr double secondHarmonic = 3.2, thirdHarmonic = 3.2;

        constexpr double energyFloor = 1.0e-10;   // -100 dBFS

        double flush (double v) noexcept { return std::fabs (v) < 1.0e-30 ? 0.0 : v; }
        double gainMinusOne (double db) noexcept { return db == 0.0 ? 0.0 : std::expm1 (db * dbToNeper); }

        double held (double bandEnergy, double bodyEnergy, double startDb, double smooth) noexcept
        {
            const auto ratioDb = 10.0 * std::log10 ((bandEnergy + 1.0e-14) / (bodyEnergy + energyFloor));
            const auto t = std::clamp ((ratioDb - (startDb + 3.0 - 6.0 * smooth)) / kneeDb, 0.0, 1.0);
            return t * t * (3.0 - 2.0 * t) * (0.2 + 0.75 * smooth);
        }
    }

    float liftDb (float percent, float maxDb) noexcept
    {
        const auto t = std::isfinite (percent) ? std::clamp (percent * 0.01f, 0.0f, 1.0f) : 0.0f;
        return t <= 0.0f ? 0.0f : maxDb * std::pow (t, 1.6f);
    }

    double Engine::Biquad::run (double x) noexcept
    {
        const auto y = b0 * x + z1;
        z1 = flush (b1 * x - a1 * y + z2);
        z2 = flush (b2 * x - a2 * y);
        return y;
    }

    void Engine::Biquad::bandPass (double sr, double hz, double q) noexcept
    {
        const auto w = 2.0 * pi * std::min (hz, 0.45 * sr) / sr, al = std::sin (w) / (2.0 * q), n = 1.0 / (1.0 + al);
        b0 = al * n; b1 = 0.0; b2 = -al * n; a1 = -2.0 * std::cos (w) * n; a2 = (1.0 - al) * n;
    }

    void Engine::Biquad::lowPass (double sr, double hz, double q) noexcept
    {
        const auto w = 2.0 * pi * std::min (hz, 0.45 * sr) / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q), n = 1.0 / (1.0 + al);
        b0 = b2 = 0.5 * (1.0 - c) * n; b1 = (1.0 - c) * n; a1 = -2.0 * c * n; a2 = (1.0 - al) * n;
    }

    void Engine::Biquad::highPass (double sr, double hz, double q) noexcept
    {
        const auto w = 2.0 * pi * std::min (hz, 0.45 * sr) / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q), n = 1.0 / (1.0 + al);
        b0 = b2 = 0.5 * (1.0 + c) * n; b1 = -(1.0 + c) * n; a1 = -2.0 * c * n; a2 = (1.0 - al) * n;
    }

    void Engine::OnePoleHighPass::set (double sr, double hz) noexcept
    {
        const auto k = std::tan (pi * std::min (hz, 0.45 * sr) / sr);
        b = 1.0 / (1.0 + k);
        a = (k - 1.0) / (1.0 + k);
    }

    double Engine::OnePoleHighPass::run (double x) noexcept
    {
        const auto y = b * x + z;
        z = flush (-b * x - a * y);
        return y;
    }

    void Engine::Follower::set (double sr, double attackMs, double releaseMs) noexcept
    {
        up   = 1.0 - std::exp (-1000.0 / (attackMs * sr));
        down = 1.0 - std::exp (-1000.0 / (releaseMs * sr));
    }

    double Engine::Follower::run (double energy) noexcept
    {
        value = flush (value + (energy - value) * (energy > value ? up : down));
        return value;
    }

    double Engine::Smoothed::next (double target) noexcept
    {
        if (! primed || std::fabs (target - value) < 1.0e-7)
        {
            value = target;
            primed = true;
        }
        else
            value += (target - value) * coef;
        return value;
    }

    void Engine::prepare (double sampleRate) noexcept
    {
        rate = std::isfinite (sampleRate) && sampleRate > 0.0 ? std::clamp (sampleRate, 8000.0, 384000.0) : 48000.0;

        constexpr std::array<double, 4> order8 { 0.50979557910415917, 0.60134488693504529, 0.89997622313641571, 2.5629154477415055 };
        constexpr std::array<double, 2> order4 { 0.54119610014619698, 1.3065629648763766 };
        for (auto& c : channels)
        {
            c.bell.bandPass (rate, bellHz, bellQ);
            c.shelfA.set (rate, shelfHz);
            c.shelfB.set (rate, shelfHz);
            c.bodyDetect.set (rate, 200.0);        // so a kick does not pump the top end
            c.airDetect.highPass (rate, 7000.0, 0.7071);
            c.sourceHigh.highPass (rate, sourceLowHz, 0.7071);
            for (size_t i = 0; i < order8.size(); ++i)
                c.sourceLow[i].lowPass (rate, sourceHighHz, order8[i]);
            for (size_t i = 0; i < order4.size(); ++i)
                c.returnHigh[i].highPass (rate, returnHz, order4[i]);
        }

        // The whole-signal level falls slowly, so breath after a word still counts as quiet detail.
        bodyLevel.set (rate, 8.0, 350.0);
        presenceLevel.set (rate, 2.0, 80.0);
        airLevel.set (rate, 1.5, 70.0);
        sourceLevel.set (rate, 15.0, 25.0);
        sourceJump.set (rate, 0.05, 4.0);

        const auto glide = 1.0 - std::exp (-1.0 / (0.02 * rate));
        for (auto* s : { &presenceDb, &airDb, &smoothAmount, &trimGain, &harmonicMix, &dynamicMix, &addedOnly })
            s->coef = glide;
        reset();
    }

    double Engine::responseDb (double hz, double sr, double presence, double air) noexcept
    {
        Biquad bell;
        OnePoleHighPass shelf;
        bell.bandPass (sr, bellHz, bellQ);
        shelf.set (sr, shelfHz);
        const auto z = std::polar (1.0, -2.0 * pi * hz / sr);
        const auto b = (bell.b0 + bell.b1 * z + bell.b2 * z * z) / (1.0 + bell.a1 * z + bell.a2 * z * z);
        const auto h = 1.0 + gainMinusOne (0.5 * air) * (shelf.b - shelf.b * z) / (1.0 + shelf.a * z);
        return 20.0 * std::log10 (std::max (1.0e-9, std::abs ((1.0 + gainMinusOne (presence) * b) * h * h)));
    }

    void Engine::reset() noexcept
    {
        for (auto& c : channels)
        {
            c.bell.clear(); c.airDetect.clear();
            c.shelfA.clear(); c.shelfB.clear(); c.bodyDetect.clear();
            c.sourceHigh.clear();
            for (auto& f : c.sourceLow) f.clear();
            for (auto& f : c.returnHigh) f.clear();
        }
        for (auto* f : { &bodyLevel, &presenceLevel, &airLevel, &sourceLevel, &sourceJump })
            f->value = 0.0;
        for (auto* s : { &presenceDb, &airDb, &smoothAmount, &trimGain, &harmonicMix, &dynamicMix, &addedOnly })
            s->primed = false;
        heldPresence.store (0.0f, std::memory_order_relaxed);
        heldAir.store (0.0f, std::memory_order_relaxed);
    }

    void Engine::process (float* left, float* right, int numSamples, const Settings& s) noexcept
    {
        if (left == nullptr || numSamples <= 0)
            return;

        const int count = right != nullptr && right != left ? 2 : 1;
        std::array<float*, 2> io { left, right };

        const auto wantPresence = static_cast<double> (liftDb (s.presence, presenceMaxDb));
        const auto wantAir      = static_cast<double> (liftDb (s.air, airMaxDb));
        const auto wantSmooth   = std::isfinite (s.smooth) ? std::clamp (static_cast<double> (s.smooth) * 0.01, 0.0, 1.0) : 0.5;
        const auto wantTrim     = std::isfinite (s.trimDb) ? 1.0 + gainMinusOne (std::clamp (static_cast<double> (s.trimDb), -12.0, 12.0)) : 1.0;
        const auto wantHarmonic = s.voice == Voice::harmonics ? 1.0 : 0.0;
        const auto wantDynamic  = s.voice == Voice::fixedLift ? 0.0 : 1.0;

        const bool useHarmonics = wantHarmonic > 0.0 || harmonicMix.value > 0.0;

        double deepestPresence = 0.0, deepestAir = 0.0;
        for (int i = 0; i < numSamples; ++i)
        {
            std::array<double, 2> x {}, bell {}, source {};
            double body = 0.0, mid = 0.0, high = 0.0, drive = 0.0;
            for (int c = 0; c < count; ++c)
            {
                const auto n = static_cast<size_t> (c);
                auto& ch = channels[n];
                const auto in = io[n][i];
                x[n] = std::isfinite (in) ? static_cast<double> (in) : 0.0;
                bell[n] = ch.bell.run (x[n]);
                const auto b = ch.bodyDetect.run (x[n]), h = ch.airDetect.run (x[n]);
                if (useHarmonics)
                {
                    source[n] = ch.sourceHigh.run (x[n]);
                    drive = std::max (drive, source[n] * source[n]);   // the louder side, so mono and stereo agree; before the low-pass: see `level` below
                    for (auto& f : ch.sourceLow)
                        source[n] = f.run (source[n]);
                }
                body += b * b;
                mid += bell[n] * bell[n];
                high += h * h;
            }

            const auto smooth  = smoothAmount.next (wantSmooth);
            const auto dynamic = dynamicMix.next (wantDynamic);
            const auto bodyNow = bodyLevel.run (body);
            const auto holdP = dynamic * held (presenceLevel.run (mid), bodyNow, presenceStartDb, smooth);
            const auto holdA = dynamic * held (airLevel.run (high), bodyNow, airStartDb, smooth);
            deepestPresence = std::max (deepestPresence, holdP);
            deepestAir = std::max (deepestAir, holdA);

            const auto kp = gainMinusOne (presenceDb.next (wantPresence) * (1.0 - holdP));
            const auto airLift = airDb.next (wantAir) * (1.0 - holdA);
            const auto ka = gainMinusOne (0.5 * airLift);
            const auto kh = harmonicMix.next (wantHarmonic) * gainMinusOne (airLift);
            const auto trim = trimGain.next (wantTrim);
            const auto dryOut = addedOnly.next (hearAdded ? 1.0 : 0.0);

            // Dividing by the level of everything above 2.5 kHz keeps the shape the same at any input level. That level
            // is taken before the low-pass, so tones the low-pass removed stay removed (no aliasing from them) and a
            // source that is already bright makes fewer harmonics than a dull one.
            const auto slow  = sourceLevel.run (drive);
            const auto level = std::sqrt (4.0 * slow);
            // That level lags a sudden hit, which would overdrive the shape into a burst. Until it catches up, a fast
            // follower ducks the harmonics. A steady sound stays under the limit, so the duck then does nothing.
            const auto jump = std::max (0.0, sourceJump.run (drive) / (slow + energyFloor) - 3.0);
            const auto duck = 1.0 / (1.0 + jump * jump);
            for (int c = 0; c < count; ++c)
            {
                const auto n = static_cast<size_t> (c);
                auto& ch = channels[n];
                const auto u  = x[n] + kp * bell[n];
                const auto y1 = u + ka * ch.shelfA.run (u);
                const auto y2 = y1 + ka * ch.shelfB.run (y1);

                double shaped = 0.0;
                if (level > 1.0e-6)
                {
                    const auto v = std::clamp (source[n] / level, -2.0, 2.0);
                    shaped = duck * level * (secondHarmonic * v * v + thirdHarmonic * v * (v * v - 0.75));
                }
                if (useHarmonics)
                    for (auto& f : ch.returnHigh)
                        shaped = f.run (shaped);

                io[n][i] = static_cast<float> (trim * (y2 - dryOut * x[n] + kh * shaped));
            }
        }
        heldPresence.store (static_cast<float> (deepestPresence), std::memory_order_relaxed);
        heldAir.store (static_cast<float> (deepestAir), std::memory_order_relaxed);
    }

    // ---- The registered effect ------------------------------------------------------------------------

    namespace
    {
        class MrAirEffect final : public Effect
        {
        public:
            MrAirEffect() : Effect (EffectType::mrAir) {}

            [[nodiscard]] int latencySamples() const noexcept override { return Engine::latencySamples(); }

            void prepare (double sr, int) override
            {
                const auto rate = std::isfinite (sr) && sr > 0.0 ? std::clamp (sr, 8000.0, 384000.0) : 48000.0;
                engine.prepare (rate);
                leaseSamples.store (static_cast<int> (0.5 * rate), std::memory_order_relaxed);
                rmsCoef = 1.0 - std::exp (-1.0 / (0.065 * rate));     // about 300 ms to settle
                peakDecay = std::pow (10.0, -15.0 / (20.0 * rate));   // 15 dB a second
                reset();
            }

            void reset() noexcept override
            {
                engine.reset();
                power = { 0.0, 0.0 };
                peak = { 0.0, 0.0 };
                rmsDb.store (-120.0f, std::memory_order_relaxed);
                peakDb[0].store (-120.0f, std::memory_order_relaxed);
                peakDb[1].store (-120.0f, std::memory_order_relaxed);
                clipped.store (false, std::memory_order_relaxed);
            }

            void process (float* left, float* right, int n, const float*, const float*, double) noexcept override
            {
                if (left == nullptr || n <= 0)
                    return;
                const auto listen = listening.load (std::memory_order_relaxed) > 0;
                if (listen)
                    listening.fetch_sub (n, std::memory_order_relaxed);
                engine.setHearAdded (listen);
                engine.process (left, right, n, { param (presenceIndex), param (airIndex), param (smoothIndex), param (trimIndex), Voice::holdBack });

                const std::array<const float*, 2> out { left, right != nullptr ? right : left };
                bool over = false;
                for (size_t c = 0; c < 2; ++c)
                {
                    auto pw = power[c], pk = peak[c];
                    for (int i = 0; i < n; ++i)
                    {
                        const auto a = std::fabs (static_cast<double> (out[c][i]));
                        pw += (a * a - pw) * rmsCoef;
                        pk = std::max (a, pk * peakDecay);
                        over = over || a >= clipThreshold;
                    }
                    power[c] = flush (pw);
                    peak[c] = flush (pk);
                    peakDb[c].store (toDb (pk), std::memory_order_relaxed);
                }
                rmsDb.store (toDb (std::sqrt (std::max (power[0], power[1]))), std::memory_order_relaxed);
                if (over)
                    clipped.store (true, std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.rmsDb = rmsDb.load (std::memory_order_relaxed);
                t.peakLeftDb = peakDb[0].load (std::memory_order_relaxed);
                t.peakRightDb = peakDb[1].load (std::memory_order_relaxed);
                t.presenceHeld = engine.presenceHeld();
                t.airHeld = engine.airHeld();
                t.clipped = clipped.load (std::memory_order_relaxed);
                t.hasSignal = std::max (t.peakLeftDb, t.peakRightDb) > -90.0f;
                return t;
            }

            std::atomic<bool> clipped { false };
            std::atomic<int> listening { 0 }, leaseSamples { 24000 };   // samples of Hear added left

        private:
            static float toDb (double v) noexcept { return static_cast<float> (20.0 * std::log10 (std::max (v, 1.0e-6))); }

            Engine engine;
            std::array<double, 2> power {}, peak {};
            double rmsCoef = 0.001, peakDecay = 0.9999;
            std::atomic<float> rmsDb { -120.0f };
            std::array<std::atomic<float>, 2> peakDb { -120.0f, -120.0f };
        };

        MrAirEffect* asMrAir (Effect& fx) noexcept
        {
            return fx.type() == EffectType::mrAir ? static_cast<MrAirEffect*> (&fx) : nullptr;
        }
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "presence", "Presence", "%",    0.0f, 100.0f,  0.0f },
            ParamSpec { "air",      "Air",      "%",    0.0f, 100.0f,  0.0f },
            ParamSpec { "smooth",   "Smooth",   "%",    0.0f, 100.0f, 50.0f },
            ParamSpec { "trim",     "Trim",     "dB", -12.0f,  12.0f,  0.0f }
        };
        return list;
    }

    std::unique_ptr<Effect> create() { return std::make_unique<MrAirEffect>(); }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        return fx.type() == EffectType::mrAir ? static_cast<const MrAirEffect&> (fx).telemetry() : Telemetry {};
    }

    void resetClip (Effect& fx) noexcept
    {
        if (auto* a = asMrAir (fx))
            a->clipped.store (false, std::memory_order_relaxed);
    }

    void setHearAdded (Effect& fx, bool on) noexcept
    {
        if (auto* a = asMrAir (fx))
            a->listening.store (on ? a->leaseSamples.load (std::memory_order_relaxed) : 0, std::memory_order_relaxed);
    }

    bool hearAdded (const Effect& fx) noexcept
    {
        return fx.type() == EffectType::mrAir && static_cast<const MrAirEffect&> (fx).listening.load (std::memory_order_relaxed) > 0;
    }
}
