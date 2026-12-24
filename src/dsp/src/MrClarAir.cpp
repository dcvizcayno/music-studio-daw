#include <ms/dsp/MrClarAir.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ms::dsp::mrClarAir
{
    namespace
    {
        constexpr double pi = std::numbers::pi;
        constexpr double halfRoot = std::numbers::sqrt2 * 0.5;
        constexpr double dbToNeper = 0.11512925464970229;   // ln(10) / 20
        constexpr double clipLevel = 1.0;                   // 0 dBFS

        double gainOf (double db) noexcept { return db == 0.0 ? 1.0 : std::exp (db * dbToNeper); }
        double flush (double v) noexcept { return std::fabs (v) < 1.0e-30 ? 0.0 : v; }
        float toDb (double v) noexcept { return static_cast<float> (20.0 * std::log10 (std::max (v, 1.0e-6))); }

        float within (float v, float lo, float hi, float otherwise) noexcept { return std::isfinite (v) ? std::clamp (v, lo, hi) : otherwise; }

        /** First-order high shelf minus one. As the gain rises the start of the slope moves down from `hz` by
            gain^-spread and its end moves up by gain^(1 - spread). Fitted to the analog curve, so the shape holds
            at 44.1 kHz even when the corner is above the audible range. */
        Coefficients firstOrder (double hz, double spread, double db, double sr) noexcept
        {
            if (db == 0.0)
                return {};
            const auto g = gainOf (db), nyquist = 0.5 * sr;
            const auto start = hz * std::pow (g, -spread) / nyquist, end = hz * std::pow (g, 1.0 - spread) / nyquist;
            constexpr double fit = 0.9;
            const auto phi = 1.0 - std::cos (pi * fit);
            const auto root = [&] (double f)
            {
                const auto q = (2.0 / (pi * pi)) * (1.0 / (fit * fit) + 1.0 / (f * f)) - 1.0 / phi;
                return -q / (1.0 + q + std::sqrt (1.0 + 2.0 * q));
            };
            const auto pole = root (end), zero = root (start);
            const auto b0 = (1.0 + pole) / (1.0 + zero);
            return { b0 - 1.0, b0 * zero - pole, 0.0, pole, 0.0 };
        }

        /** Second-order high shelf minus one, with its slope starting at `hz`. The poles are mapped exactly and the
            numerator is fitted to the analog magnitude at 0 Hz, 8 kHz and 18 kHz. */
        Coefficients secondOrder (double hz, double q, double db, double sr) noexcept
        {
            if (db == 0.0)
                return {};
            const auto g = gainOf (db), poleHz = hz * std::sqrt (g);
            const auto w = 2.0 * pi * poleHz / sr, r = std::exp (-w / (2.0 * q));
            const auto a1 = -2.0 * r * std::cos (w * std::sqrt (std::max (0.0, 1.0 - 1.0 / (4.0 * q * q)))), a2 = r * r;
            const auto dc = (1.0 + a1 + a2) * (1.0 + a1 + a2), top = (1.0 - a1 + a2) * (1.0 - a1 + a2), mid = -4.0 * a2;
            struct Point { double p, m, v; };
            const auto at = [&] (double f)
            {
                f = std::min (f, 0.45 * sr);
                const auto s = std::sin (pi * f / sr);
                const auto p = s * s, m = 4.0 * p * (1.0 - p);
                const auto section = [&] (double corner)
                {
                    const auto t = f / corner;
                    return (1.0 - t * t) * (1.0 - t * t) + t * t / (q * q);
                };
                return Point { p, m, section (hz) / section (poleHz) * (dc * (1.0 - p) + top * p + mid * m) - dc * (1.0 - p) };
            };
            const auto lo = at (std::min (8000.0, 0.2 * sr)), hi = at (18000.0);
            const auto det = lo.p * hi.m - hi.p * lo.m;
            const auto b1sq = std::max (0.0, (lo.v * hi.m - hi.v * lo.m) / det);
            const auto b2sq = (lo.p * hi.v - hi.p * lo.v) / det;
            const auto rootDc = std::sqrt (dc), rootTop = std::sqrt (b1sq), sum = 0.5 * (rootDc + rootTop);
            const auto b0 = 0.5 * (sum + std::sqrt (std::max (0.0, sum * sum + b2sq)));
            return { b0 - 1.0, 0.5 * (rootDc - rootTop) - a1, -b2sq / (4.0 * b0) - a2, a1, a2 };
        }
    }

    float Lane::playedContourDb() const noexcept
    {
        if (contour == Contour::out)
            return 0.0f;
        const auto amount = within (contourDb, 0.0f, contourMaxDb, 0.0f);
        return contourCut && amount > 0.0f ? -std::min (amount, contourCutMaxDb) : amount;
    }

    float Lane::playedShineDb() const noexcept { return shineIn ? within (shineDb, 0.0f, shineMaxDb, 0.0f) : 0.0f; }

    std::complex<double> Coefficients::at (double w) const noexcept
    {
        const auto z1 = std::polar (1.0, -w), z2 = z1 * z1;
        return (c0 + c1 * z1 + c2 * z2) / (1.0 + a1 * z1 + a2 * z2);
    }

    Coefficients contourShelf (Contour c, double db, double sr) noexcept
    {
        if (c == Contour::out)
            return {};
        return firstOrder (c == Contour::broad ? 800.0 : 3000.0, 0.5, db, sr);
    }

    Coefficients shineShelf (Shine s, double db, double sr) noexcept
    {
        switch (s)
        {
            case Shine::crisp:  return firstOrder (4500.0, 0.5, db, sr);
            case Shine::bright: return firstOrder (8500.0, 0.65, db, sr);
            case Shine::glass:  return firstOrder (18500.0, 0.85, db, sr);
            case Shine::breath: break;
        }
        return secondOrder (12000.0, 0.6, db, sr);
    }

    Response responseAt (const Lane& lane, double hz, double sr) noexcept
    {
        const auto w = 2.0 * pi * std::clamp (hz, 0.0, 0.5 * sr) / sr;
        const auto c = contourShelf (lane.contour, lane.playedContourDb(), sr).at (w);
        const auto s = shineShelf (lane.shine, lane.playedShineDb(), sr).at (w);
        const auto db = [] (std::complex<double> h) { return 20.0 * std::log10 (std::max (std::abs (1.0 + h), 1.0e-6)); };
        return { db (c), db (s), db (c + s) };
    }

    // ---- Engine ---------------------------------------------------------------------------------------

    double Engine::Shelf::run (double x) noexcept
    {
        const auto y = flush (now.c0 * x + now.c1 * x1 + now.c2 * x2 - now.a1 * y1 - now.a2 * y2);
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }

    void Engine::Shelf::aim (const Coefficients& to, bool jump) noexcept
    {
        if (jump)
        {
            now = to;
            step = {};
            return;
        }
        constexpr double k = 1.0 / tick;
        step = { (to.c0 - now.c0) * k, (to.c1 - now.c1) * k, (to.c2 - now.c2) * k, (to.a1 - now.a1) * k, (to.a2 - now.a2) * k };
    }

    void Engine::Shelf::advance() noexcept
    {
        now.c0 += step.c0;
        now.c1 += step.c1;
        now.c2 += step.c2;
        now.a1 += step.a1;
        now.a2 += step.a2;
    }

    void Engine::Path::run (double l, double r, bool stereo, double& dl, double& dr) noexcept
    {
        const auto ms = stereo && mode == Mode::midSide;
        const auto a = ms ? (l + r) * halfRoot : l, b = ms ? (l - r) * halfRoot : r;
        const auto ya = contourShelf[0].run (a) + shineShelf[0].run (a);
        const auto yb = stereo ? contourShelf[1].run (b) + shineShelf[1].run (b) : 0.0;
        dl = ms ? (ya + yb) * halfRoot : ya;
        dr = ms ? (ya - yb) * halfRoot : yb;
    }

    bool Engine::Glide::towards (double target, double coef) noexcept
    {
        if (value == target)
            return false;
        value += (target - value) * coef;
        if (std::fabs (target - value) < 0.002)
            value = target;
        return true;
    }

    void Engine::prepare (double sr) noexcept
    {
        rate = std::isfinite (sr) && sr > 0.0 ? std::clamp (sr, 8000.0, 384000.0) : 48000.0;
        tickCoef = 1.0 - std::exp (-tick / (0.006 * rate));
        trimCoef = 1.0 - std::exp (-1.0 / (0.006 * rate));
        fadeStep = 1.0 / (0.020 * rate);
        vuCoef = 1.0 - std::exp (-1.0 / (0.065 * rate));     // 99 % in 300 ms
        peakDecay = std::pow (10.0, -15.0 / (20.0 * rate));  // 15 dB a second
        reset();
    }

    void Engine::reset() noexcept
    {
        paths = {};
        active = tickLeft = 0;
        fade = 1.0;
        primed = moving = false;
        contourGain = {};
        shineGain = {};
        vu = 0.0;
        inPeak = {};
        outPeak = {};
        for (auto* a : { &inDb[0], &inDb[1], &outDb[0], &outDb[1], &vuShown })
            a->store (-120.0f, std::memory_order_relaxed);
        resetClip();
    }

    void Engine::resetClip() noexcept
    {
        inClip.store (false, std::memory_order_relaxed);
        outClip.store (false, std::memory_order_relaxed);
    }

    Telemetry Engine::telemetry() const noexcept
    {
        Telemetry t;
        for (size_t c = 0; c < 2; ++c)
        {
            t.inputPeakDb[c] = inDb[c].load (std::memory_order_relaxed);
            t.outputPeakDb[c] = outDb[c].load (std::memory_order_relaxed);
        }
        t.vuDb = vuShown.load (std::memory_order_relaxed);
        t.inputClipped = inClip.load (std::memory_order_relaxed);
        t.outputClipped = outClip.load (std::memory_order_relaxed);
        return t;
    }

    void Engine::aim (Path& p, bool jump) noexcept
    {
        for (size_t side = 0; side < 2; ++side)
        {
            const auto lane = p.mode == Mode::stereo ? size_t { 0 } : side;
            p.contourShelf[side].aim (contourShelf (p.contour[lane], contourGain[lane].value, rate), jump);
            p.shineShelf[side].aim (shineShelf (p.shine[lane], shineGain[lane].value, rate), jump);
        }
    }

    void Engine::process (float* left, float* right, int n, const Settings& s) noexcept
    {
        if (left == nullptr || n <= 0)
            return;
        const auto stereo = right != nullptr;
        const auto inTarget = gainOf (within (s.inputDb, -12.0f, 12.0f, 0.0f)), outTarget = gainOf (within (s.outputDb, -12.0f, 12.0f, 0.0f));
        const std::array<double, 2> contourTarget { s.lanes[0].playedContourDb(), s.lanes[1].playedContourDb() };
        const std::array<double, 2> shineTarget { s.lanes[0].playedShineDb(), s.lanes[1].playedShineDb() };

        const auto dress = [&] (Path& p)
        {
            p.mode = s.mode;
            for (size_t i = 0; i < 2; ++i)
            {
                p.shine[i] = s.lanes[i].shine;
                if (s.lanes[i].contour != Contour::out)   // Out glides to 0 dB on the shape it had
                    p.contour[i] = s.lanes[i].contour;
            }
        };
        const auto wantsOther = [&] (const Path& p)
        {
            if (p.mode != s.mode)
                return true;
            for (size_t i = 0; i < 2; ++i)
                if (p.shine[i] != s.lanes[i].shine || (s.lanes[i].contour != Contour::out && p.contour[i] != s.lanes[i].contour))
                    return true;
            return false;
        };

        if (! primed)
        {
            primed = true;
            inGain = inTarget;
            outGain = outTarget;
            for (size_t i = 0; i < 2; ++i)
            {
                contourGain[i].value = contourTarget[i];
                shineGain[i].value = shineTarget[i];
            }
            dress (paths[static_cast<size_t> (active)]);
            aim (paths[static_cast<size_t> (active)], true);
        }

        const std::array<float*, 2> io { left, right };
        const size_t channels = stereo ? 2 : 1;
        bool overIn = false, overOut = false;
        for (int i = 0; i < n; ++i)
        {
            if (tickLeft == 0)
            {
                tickLeft = tick;
                if (fade >= 1.0 && wantsOther (paths[static_cast<size_t> (active)]))
                {
                    active = 1 - active;
                    auto& next = paths[static_cast<size_t> (active)];
                    next = {};
                    dress (next);
                    aim (next, true);
                    fade = 0.0;
                }
                const auto was = moving;
                moving = false;
                for (size_t k = 0; k < 2; ++k)
                {
                    moving = contourGain[k].towards (contourTarget[k], tickCoef) || moving;
                    moving = shineGain[k].towards (shineTarget[k], tickCoef) || moving;
                }
                if (moving || was)   // once more after the last move, which ends every step at zero
                {
                    aim (paths[static_cast<size_t> (active)], ! moving);
                    if (fade < 1.0)
                        aim (paths[static_cast<size_t> (1 - active)], ! moving);
                }
            }
            --tickLeft;

            inGain = std::fabs (inTarget - inGain) < 1.0e-6 ? inTarget : inGain + (inTarget - inGain) * trimCoef;
            outGain = std::fabs (outTarget - outGain) < 1.0e-6 ? outTarget : outGain + (outTarget - outGain) * trimCoef;

            std::array<double, 2> x {};
            for (size_t c = 0; c < channels; ++c)
            {
                const auto v = static_cast<double> (io[c][i]);
                x[c] = std::isfinite (v) ? v * inGain : 0.0;
            }

            auto& path = paths[static_cast<size_t> (active)];
            std::array<double, 2> d {};
            path.run (x[0], x[1], stereo, d[0], d[1]);
            if (moving)
                for (size_t k = 0; k < 2; ++k)
                {
                    path.contourShelf[k].advance();
                    path.shineShelf[k].advance();
                }
            if (fade < 1.0)
            {
                auto& old = paths[static_cast<size_t> (1 - active)];
                std::array<double, 2> e {};
                old.run (x[0], x[1], stereo, e[0], e[1]);
                if (moving)
                    for (size_t k = 0; k < 2; ++k)
                    {
                        old.contourShelf[k].advance();
                        old.shineShelf[k].advance();
                    }
                fade = std::min (1.0, fade + fadeStep);
                for (size_t c = 0; c < 2; ++c)
                    d[c] = e[c] + (d[c] - e[c]) * fade;
            }

            double rectified = 0.0;
            for (size_t c = 0; c < channels; ++c)
            {
                const auto y = (x[c] + d[c]) * outGain;
                io[c][i] = static_cast<float> (y);
                const auto a = std::fabs (x[c]), b = std::fabs (y);
                inPeak[c] = std::max (a, inPeak[c] * peakDecay);
                outPeak[c] = std::max (b, outPeak[c] * peakDecay);
                overIn = overIn || a >= clipLevel;
                overOut = overOut || b >= clipLevel;
                rectified += b;
            }
            vu += (rectified / static_cast<double> (channels) - vu) * vuCoef;
        }

        vu = flush (vu);
        for (size_t c = 0; c < 2; ++c)
        {
            const auto from = stereo ? c : size_t { 0 };
            inPeak[c] = flush (inPeak[c]);
            outPeak[c] = flush (outPeak[c]);
            inDb[c].store (toDb (inPeak[from]), std::memory_order_relaxed);
            outDb[c].store (toDb (outPeak[from]), std::memory_order_relaxed);
        }
        vuShown.store (toDb (vu * 0.5 * pi), std::memory_order_relaxed);   // a sine's average is 2 / pi of its peak
        if (overIn)
            inClip.store (true, std::memory_order_relaxed);
        if (overOut)
            outClip.store (true, std::memory_order_relaxed);
    }

    // ---- The registered effect ------------------------------------------------------------------------

    namespace
    {
        class MrClarAirEffect final : public Effect
        {
        public:
            MrClarAirEffect() : Effect (EffectType::mrClarAir) {}

            [[nodiscard]] int latencySamples() const noexcept override { return Engine::latencySamples(); }
            void prepare (double sr, int) override { engine.prepare (sr); }
            void reset() noexcept override { engine.reset(); }

            void process (float* left, float* right, int n, const float*, const float*, double) noexcept override
            {
                std::array<float, paramCount> v {};
                for (int i = 0; i < paramCount; ++i)
                    v[static_cast<size_t> (i)] = param (i);
                engine.process (left, right, n, settingsFrom (v));
            }

            Engine engine;
        };
    }

    Settings settingsFrom (const std::array<float, paramCount>& v) noexcept
    {
        const auto at = [&] (int i) { return v[static_cast<size_t> (i)]; };
        const auto choice = [&] (int i, int last, int otherwise) { return std::isfinite (at (i)) ? std::clamp (static_cast<int> (std::lround (std::clamp (at (i), -1.0f, 100.0f))), 0, last) : otherwise; };
        Settings s;
        s.inputDb = at (inputIndex);
        s.outputDb = at (outputIndex);
        s.mode = static_cast<Mode> (choice (modeIndex, 2, 0));
        for (int l = 0; l < 2; ++l)
        {
            auto& lane = s.lanes[static_cast<size_t> (l)];
            lane.contour = static_cast<Contour> (choice (laneParam (l, contourShape), 2, 1));
            lane.contourCut = at (laneParam (l, contourCut)) >= 0.5f;
            lane.contourDb = at (laneParam (l, contourAmount));
            lane.shineIn = at (laneParam (l, shineIn)) >= 0.5f;
            lane.shine = static_cast<Shine> (choice (laneParam (l, shineShape), 3, 1));
            lane.shineDb = at (laneParam (l, shineAmount));
        }
        return s;
    }

    const std::vector<ParamSpec>& specs()
    {
        // Ids, order and ranges are permanent: songs, presets and automation store them.
        static const std::vector<ParamSpec> list {
            ParamSpec { "inputDb",       "Input",           "dB", -12.0f, 12.0f, 0.0f },
            ParamSpec { "outputDb",      "Output",          "dB", -12.0f, 12.0f, 0.0f },
            ParamSpec { "mode",          "Mode",            "",     0.0f,  2.0f, 0.0f, false, false, "Stereo|Dual mono|Mid-Side" },
            ParamSpec { "contourShape1", "Contour shape 1", "",     0.0f,  2.0f, 1.0f, false, false, "Broad|Upper|Out" },
            ParamSpec { "contourCut1",   "Contour cut 1",   "",     0.0f,  1.0f, 0.0f, false, true },
            ParamSpec { "contourDb1",    "Contour 1",       "dB",   0.0f, 15.0f, 0.0f },
            ParamSpec { "shineIn1",      "Shine in 1",      "",     0.0f,  1.0f, 1.0f, false, true },
            ParamSpec { "shineShape1",   "Shine shape 1",   "",     0.0f,  3.0f, 1.0f, false, false, "Crisp|Bright|Glass|Breath" },
            ParamSpec { "shineDb1",      "Shine 1",         "dB",   0.0f, 12.0f, 0.0f },
            ParamSpec { "contourShape2", "Contour shape 2", "",     0.0f,  2.0f, 1.0f, false, false, "Broad|Upper|Out" },
            ParamSpec { "contourCut2",   "Contour cut 2",   "",     0.0f,  1.0f, 0.0f, false, true },
            ParamSpec { "contourDb2",    "Contour 2",       "dB",   0.0f, 15.0f, 0.0f },
            ParamSpec { "shineIn2",      "Shine in 2",      "",     0.0f,  1.0f, 1.0f, false, true },
            ParamSpec { "shineShape2",   "Shine shape 2",   "",     0.0f,  3.0f, 1.0f, false, false, "Crisp|Bright|Glass|Breath" },
            ParamSpec { "shineDb2",      "Shine 2",         "dB",   0.0f, 12.0f, 0.0f }
        };
        return list;
    }

    std::unique_ptr<Effect> create() { return std::make_unique<MrClarAirEffect>(); }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        return fx.type() == EffectType::mrClarAir ? static_cast<const MrClarAirEffect&> (fx).engine.telemetry() : Telemetry {};
    }

    void resetClip (Effect& fx) noexcept
    {
        if (fx.type() == EffectType::mrClarAir)
            static_cast<MrClarAirEffect&> (fx).engine.resetClip();
    }
}
