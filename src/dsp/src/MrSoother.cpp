#include <ms/dsp/MrSoother.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

namespace ms::dsp::mrSoother
{
    namespace
    {
        constexpr double kPi = std::numbers::pi;
        constexpr double kLn10 = 2.302585092994046;
        constexpr int kMaxCells = 256;
        constexpr int kSpecCells = 200;     // log grid used by the spectral path (20 Hz .. ~20 kHz)
        constexpr int kLlCells = 24;        // log grid used by the zero-latency tracking path
        constexpr double kGridMinHz = 20.0;
        constexpr double kLlMinHz = 30.0;
        constexpr double kMaskDb = 24.0;    // attention taken away by cut / pass / reject masks
        constexpr double kSafetyCutDb = 30.0;
        constexpr int kMaxFrame = 4096;

        [[nodiscard]] inline double clampd (double v, double lo, double hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }
        [[nodiscard]] inline double finiteOr (double v, double fallback) noexcept { return std::isfinite (v) ? v : fallback; }
        [[nodiscard]] inline double dbToLin (double db) noexcept { return std::exp (db * (kLn10 / 20.0)); }
        [[nodiscard]] inline double smoothstep01 (double t) noexcept { t = clampd (t, 0.0, 1.0); return t * t * (3.0 - 2.0 * t); }
        [[nodiscard]] inline double toDb (double power) noexcept { return 10.0 * std::log10 (power + 1.0e-14); }

        [[nodiscard]] inline float sanitizeIn (float x) noexcept
        {
            if (! std::isfinite (x))
                return 0.0f;
            if (std::fabs (x) < 1.0e-20f)
                return 0.0f;
            return std::clamp (x, -64.0f, 64.0f);
        }

        // ------------------------------------------------------------------------------------------
        // Parameter table
        [[nodiscard]] std::string twoDigits (int n)
        {
            char buf[8];
            std::snprintf (buf, sizeof buf, "%02d", n);
            return buf;
        }

        const std::vector<ParamSpec>& buildSpecs()
        {
            static std::vector<std::string> strings;
            static std::vector<ParamSpec> list;
            strings.clear();
            strings.reserve (static_cast<size_t> (bandCount) * paramsPerBand * 2 + 8);
            auto keep = [&] (const std::string& s) -> const char*
            {
                strings.push_back (s);
                return strings.back().c_str();
            };
            // ParamSpec { id, name, unit, min, max, default, logarithmic, toggle, choices }
            list = {
                ParamSpec { "mode",           "Mode",             "",    0.0f, 1.0f, 0.0f, false, false, "Soft|Hard" },
                ParamSpec { "depth",          "Depth",            "%",   0.0f, 100.0f, 44.0f, false, false, nullptr },
                ParamSpec { "detail",         "Detail",           "%",   0.0f, 100.0f, 68.0f, false, false, nullptr },
                ParamSpec { "attackMs",       "Attack",           "ms",  1.0f, 100.0f, 9.0f, true, false, nullptr },
                ParamSpec { "releaseMs",      "Release",          "ms",  20.0f, 600.0f, 105.0f, true, false, nullptr },
                ParamSpec { "tiltDetailLo",   "Detail Tilt Low",  "%",   -40.0f, 40.0f, -18.0f, false, false, nullptr },
                ParamSpec { "tiltDetailHi",   "Detail Tilt High", "%",   -40.0f, 40.0f, 20.0f, false, false, nullptr },
                ParamSpec { "tiltAttackLo",   "Attack Tilt Low",  "oct", -2.0f, 2.0f, 0.5f, false, false, nullptr },
                ParamSpec { "tiltAttackHi",   "Attack Tilt High", "oct", -2.0f, 2.0f, -0.5f, false, false, nullptr },
                ParamSpec { "tiltReleaseLo",  "Release Tilt Low", "oct", -2.0f, 2.0f, 0.4f, false, false, nullptr },
                ParamSpec { "tiltReleaseHi",  "Release Tilt High", "oct", -2.0f, 2.0f, -0.4f, false, false, nullptr },
                ParamSpec { "lowHz",          "Window Low",       "Hz",  20.0f, 20000.0f, 250.0f, true, false, nullptr },
                ParamSpec { "highHz",         "Window High",      "Hz",  20.0f, 20000.0f, 15000.0f, true, false, nullptr },
                ParamSpec { "stereoMode",     "Stereo Mode",      "",    0.0f, 1.0f, 0.0f, false, false, "L/R|M/S" },
                ParamSpec { "link",           "Link",             "%",   0.0f, 100.0f, 100.0f, false, false, nullptr },
                ParamSpec { "focus",          "Focus",            "%",   -100.0f, 100.0f, 0.0f, false, false, nullptr },
                ParamSpec { "keyMode",        "Key",              "",    0.0f, 1.0f, 0.0f, false, false, "Internal|External" },
                ParamSpec { "maxCutDb",       "Max Cut",          "dB",  0.0f, 12.0f, 4.0f, false, false, nullptr },
                ParamSpec { "wetTrimDb",      "Wet Trim",         "dB",  -12.0f, 12.0f, 0.0f, false, false, nullptr },
                ParamSpec { "mix",            "Mix",              "%",   0.0f, 100.0f, 92.0f, false, false, nullptr },
                ParamSpec { "outDb",          "Output",           "dB",  -12.0f, 12.0f, 0.0f, false, false, nullptr },
                ParamSpec { "quality",        "Quality",          "",    0.0f, 2.0f, 0.0f, false, false, "Normal|High|Ultra" },
                ParamSpec { "phase",          "Phase",            "",    0.0f, 1.0f, 0.0f, false, false, "Minimum|Linear" },
                ParamSpec { "lowLatency",     "Low Latency",      "",    0.0f, 1.0f, 0.0f, false, true,  nullptr } };

            for (int b = 0; b < bandCount; ++b)
            {
                const std::string pre = "b" + twoDigits (b + 1) + "_";
                const std::string lab = "Band " + std::to_string (b + 1) + " ";
                auto add = [&] (const char* idSuffix, const char* nameSuffix, const char* unit, float lo, float hi, float def,
                                bool logarithmic, bool toggle, const char* choices)
                {
                    list.push_back (ParamSpec { keep (pre + idSuffix), keep (lab + nameSuffix), unit, lo, hi, def, logarithmic, toggle, choices });
                };
                const bool first = b == 0, second = b == 1;
                add ("enabled", "Enabled",     "",   0.0f, 1.0f, (first || second) ? 1.0f : 0.0f, false, true, nullptr);
                add ("shape",   "Shape",       "",   0.0f, 7.0f, 0.0f, false, false, "Bell|Low Shelf|High Shelf|Low Cut|High Cut|Band Pass|Band Reject|Tilt");
                add ("freq",    "Frequency",   "Hz", 20.0f, 20000.0f, first ? 4800.0f : (second ? 7200.0f : 1000.0f), true, false, nullptr);
                add ("sens",    "Sensitivity", "dB", -12.0f, 12.0f, first ? 5.0f : (second ? 3.0f : 0.0f), false, false, nullptr);
                add ("q",       "Q",           "",   0.3f, 12.0f, first ? 1.35f : (second ? 1.7f : 1.0f), true, false, nullptr);
                add ("slope",   "Slope",       "dB/oct", 6.0f, 48.0f, 12.0f, false, false, nullptr);
                add ("focus",   "Focus",       "%",  -100.0f, 100.0f, 0.0f, false, false, nullptr);
            }
            return list;
        }

        // ------------------------------------------------------------------------------------------
        // Configuration snapshot read from the parameters
        struct BandCfg
        {
            bool on = false;
            int shape = 0;
            double freq = 1000.0, sens = 0.0, q = 1.0, slope = 12.0, focus = 0.0;   // focus -1..1
        };

        struct Cfg
        {
            bool hard = false;
            double depth = 0.44, detail = 0.68, attackMs = 9.0, releaseMs = 105.0;
            double tiltDetailLo = -18.0, tiltDetailHi = 20.0, tiltAttackLo = 0.5, tiltAttackHi = -0.5, tiltReleaseLo = 0.4, tiltReleaseHi = -0.4;
            double lowHz = 250.0, highHz = 15000.0;
            bool ms = false;
            double link = 1.0, focus = 0.0;
            bool external = false;
            double maxCutDb = 4.0;       // 0 = Off
            double wetTrimDb = 0.0, mix = 0.92, outDb = 0.0;
            int quality = 0, phase = 0;
            bool lowLatency = false;
            std::array<BandCfg, bandCount> bands {};
        };

        [[nodiscard]] double readParam (const Effect& fx, int index, double lo, double hi, double def) noexcept
        {
            return clampd (finiteOr (static_cast<double> (fx.param (index)), def), lo, hi);
        }

        [[nodiscard]] Cfg readCfg (const Effect& fx) noexcept
        {
            Cfg c;
            c.hard = readParam (fx, modeIndex, 0, 1, 0) >= 0.5;
            c.depth = readParam (fx, depthIndex, 0, 100, 44) * 0.01;
            c.detail = readParam (fx, detailIndex, 0, 100, 68) * 0.01;
            c.attackMs = readParam (fx, attackMsIndex, 1, 100, 9);
            c.releaseMs = readParam (fx, releaseMsIndex, 20, 600, 105);
            c.tiltDetailLo = readParam (fx, tiltDetailLoIndex, -40, 40, -18);
            c.tiltDetailHi = readParam (fx, tiltDetailHiIndex, -40, 40, 20);
            c.tiltAttackLo = readParam (fx, tiltAttackLoIndex, -2, 2, 0.5);
            c.tiltAttackHi = readParam (fx, tiltAttackHiIndex, -2, 2, -0.5);
            c.tiltReleaseLo = readParam (fx, tiltReleaseLoIndex, -2, 2, 0.4);
            c.tiltReleaseHi = readParam (fx, tiltReleaseHiIndex, -2, 2, -0.4);
            c.lowHz = readParam (fx, lowHzIndex, 20, 20000, 250);
            c.highHz = readParam (fx, highHzIndex, 20, 20000, 15000);
            c.ms = readParam (fx, stereoModeIndex, 0, 1, 0) >= 0.5;
            c.link = readParam (fx, linkIndex, 0, 100, 100) * 0.01;
            c.focus = readParam (fx, focusIndex, -100, 100, 0) * 0.01;
            c.external = readParam (fx, keyModeIndex, 0, 1, 0) >= 0.5;
            const double cap = readParam (fx, maxCutDbIndex, 0, 12, 4);
            c.maxCutDb = cap <= 0.0 ? 0.0 : clampd (cap, maxCutFloorDb, maxCutCeilingDb);
            c.wetTrimDb = readParam (fx, wetTrimDbIndex, -12, 12, 0);
            c.mix = readParam (fx, mixIndex, 0, 100, 92) * 0.01;
            c.outDb = readParam (fx, outDbIndex, -12, 12, 0);
            c.quality = static_cast<int> (std::lround (readParam (fx, qualityIndex, 0, 2, 0)));
            c.phase = static_cast<int> (std::lround (readParam (fx, phaseIndex, 0, 1, 0)));
            c.lowLatency = readParam (fx, lowLatencyIndex, 0, 1, 0) >= 0.5;
            for (int b = 0; b < bandCount; ++b)
            {
                auto& s = c.bands[static_cast<size_t> (b)];
                const double defFreq = b == 0 ? 4800.0 : (b == 1 ? 7200.0 : 1000.0);
                s.on = readParam (fx, bandParam (b, bEnabled), 0, 1, b < 2 ? 1 : 0) >= 0.5;
                s.shape = static_cast<int> (std::lround (readParam (fx, bandParam (b, bShape), 0, 7, 0)));
                s.freq = readParam (fx, bandParam (b, bFreq), 20, 20000, defFreq);
                s.sens = readParam (fx, bandParam (b, bSens), -12, 12, 0);
                s.q = readParam (fx, bandParam (b, bQ), 0.3, 12, 1);
                s.slope = readParam (fx, bandParam (b, bSlope), 6, 48, 12);
                s.focus = readParam (fx, bandParam (b, bFocus), -100, 100, 0) * 0.01;
            }
            return c;
        }

        // ------------------------------------------------------------------------------------------
        // Frequency weighting helpers shared by the detector and the editor curves
        [[nodiscard]] inline double tiltBlend (double hz) noexcept
        {
            const double u = clampd (std::log2 (std::max (hz, 1.0) / 500.0) * 0.5, 0.0, 1.0);
            return u * u * (3.0 - 2.0 * u);
        }
        [[nodiscard]] double detailPctAt (const Cfg& c, double hz) noexcept
        {
            const double s = tiltBlend (hz);
            return clampd (c.detail * 100.0 + (c.tiltDetailLo + (c.tiltDetailHi - c.tiltDetailLo) * s), 0.0, 100.0);
        }
        [[nodiscard]] double attackMsEff (const Cfg& c, double hz) noexcept
        {
            const double s = tiltBlend (hz);
            return clampd (c.attackMs * std::exp2 (c.tiltAttackLo + (c.tiltAttackHi - c.tiltAttackLo) * s), 0.25, 400.0);
        }
        [[nodiscard]] double releaseMsEff (const Cfg& c, double hz) noexcept
        {
            const double s = tiltBlend (hz);
            return clampd (c.releaseMs * std::exp2 (c.tiltReleaseLo + (c.tiltReleaseHi - c.tiltReleaseLo) * s), 5.0, 2400.0);
        }

        [[nodiscard]] double bandSens (const BandCfg& b, double hz, int channel) noexcept
        {
            if (! b.on)
                return 0.0;
            const double x = std::log2 (std::max (hz, 1.0) / b.freq);
            const double k = b.slope / 6.0 * 1.1;
            const double sig = 0.6 / b.q;
            const double fo = channel == 0 ? (b.focus > 0.0 ? 1.0 - b.focus : 1.0) : (b.focus < 0.0 ? 1.0 + b.focus : 1.0);
            auto lowW = [&] { return 1.0 / (1.0 + std::exp (clampd (k * x, -40.0, 40.0))); };    // 1 below the corner
            auto bell = [&] { return std::exp (-0.5 * (x / sig) * (x / sig)); };
            double v = 0.0;
            switch (static_cast<Shape> (b.shape))
            {
                case Shape::bell:       v = b.sens * bell(); break;
                case Shape::lowShelf:   v = b.sens * lowW(); break;
                case Shape::highShelf:  v = b.sens * (1.0 - lowW()); break;
                case Shape::lowCut:     v = -kMaskDb * lowW(); break;
                case Shape::highCut:    v = -kMaskDb * (1.0 - lowW()); break;
                case Shape::bandPass:   v = -kMaskDb * (1.0 - bell()); break;
                case Shape::bandReject: v = -kMaskDb * bell(); break;
                case Shape::tilt:       v = b.sens * (2.0 * (1.0 - lowW()) - 1.0); break;
            }
            return v * fo;
        }

        [[nodiscard]] double sensTotal (const Cfg& c, double hz, int channel) noexcept
        {
            double s = 0.0;
            for (const auto& b : c.bands)
                s += bandSens (b, hz, channel);
            return clampd (s, -36.0, 24.0);
        }

        [[nodiscard]] double windowWeight (const Cfg& c, double hz, double sampleRate) noexcept
        {
            double lo = std::min (c.lowHz, c.highHz), hi = std::max (c.lowHz, c.highHz);
            hi = std::min (hi, 0.49 * std::max (sampleRate, 8000.0));
            lo = std::max (20.0, std::min (lo, hi));
            hi = std::max (hi, lo * 1.1);
            if (hz < lo || hz > hi)
                return 0.0;
            const double lt = lo <= 20.5 ? 1.0 : smoothstep01 (std::log2 (hz / lo) / 0.5);
            const double ht = hi >= 19500.0 ? 1.0 : smoothstep01 (std::log2 (hi / hz) / 0.5);
            return lt * ht;
        }

        // ------------------------------------------------------------------------------------------
        // Radix-2 complex FFT (double precision, split arrays)
        class Fft
        {
        public:
            void init (int sizeIn)
            {
                n = sizeIn;
                rev.assign (static_cast<size_t> (n), 0);
                int bits = 0;
                while ((1 << bits) < n) ++bits;
                for (int i = 0; i < n; ++i)
                {
                    int r = 0;
                    for (int b = 0; b < bits; ++b)
                        if (i & (1 << b))
                            r |= 1 << (bits - 1 - b);
                    rev[static_cast<size_t> (i)] = r;
                }
                cosT.assign (static_cast<size_t> (n / 2), 0.0);
                sinT.assign (static_cast<size_t> (n / 2), 0.0);
                for (int i = 0; i < n / 2; ++i)
                {
                    cosT[static_cast<size_t> (i)] = std::cos (2.0 * kPi * i / n);
                    sinT[static_cast<size_t> (i)] = std::sin (2.0 * kPi * i / n);
                }
            }
            [[nodiscard]] int size() const noexcept { return n; }

            /** In place. forward uses e^{-i...}; inverse uses e^{+i...} and scales by 1/n. */
            void transform (double* re, double* im, bool inverse) const noexcept
            {
                for (int i = 0; i < n; ++i)
                {
                    const int j = rev[static_cast<size_t> (i)];
                    if (j > i)
                    {
                        std::swap (re[i], re[j]);
                        std::swap (im[i], im[j]);
                    }
                }
                const double sgn = inverse ? 1.0 : -1.0;
                for (int len = 2; len <= n; len <<= 1)
                {
                    const int half = len >> 1, step = n / len;
                    for (int i = 0; i < n; i += len)
                    {
                        for (int k = 0; k < half; ++k)
                        {
                            const double wr = cosT[static_cast<size_t> (k * step)];
                            const double wi = sgn * sinT[static_cast<size_t> (k * step)];
                            const int a = i + k, b = a + half;
                            const double tr = re[b] * wr - im[b] * wi;
                            const double ti = re[b] * wi + im[b] * wr;
                            re[b] = re[a] - tr; im[b] = im[a] - ti;
                            re[a] += tr;        im[a] += ti;
                        }
                    }
                }
                if (inverse)
                {
                    const double s = 1.0 / n;
                    for (int i = 0; i < n; ++i) { re[i] *= s; im[i] *= s; }
                }
            }
        private:
            int n = 0;
            std::vector<int> rev;
            std::vector<double> cosT, sinT;
        };

        // ------------------------------------------------------------------------------------------
        // Biquads (double)
        struct Biquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;
            [[nodiscard]] inline double tick (double x) noexcept
            {
                const double y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
            void clear() noexcept { z1 = z2 = 0.0; }
            void flush() noexcept
            {
                if (std::fabs (z1) < 1.0e-30) z1 = 0.0;
                if (std::fabs (z2) < 1.0e-30) z2 = 0.0;
            }
            void set (double nb0, double nb1, double nb2, double na0, double na1, double na2) noexcept
            {
                b0 = nb0 / na0; b1 = nb1 / na0; b2 = nb2 / na0; a1 = na1 / na0; a2 = na2 / na0;
            }
        };

        void designLowpass (Biquad& f, double hz, double q, double sr) noexcept
        {
            const double w = 2.0 * kPi * clampd (hz, 1.0, 0.49 * sr) / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q);
            f.set ((1.0 - c) * 0.5, 1.0 - c, (1.0 - c) * 0.5, 1.0 + al, -2.0 * c, 1.0 - al);
        }
        void designHighpass (Biquad& f, double hz, double q, double sr) noexcept
        {
            const double w = 2.0 * kPi * clampd (hz, 1.0, 0.49 * sr) / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q);
            f.set ((1.0 + c) * 0.5, -(1.0 + c), (1.0 + c) * 0.5, 1.0 + al, -2.0 * c, 1.0 - al);
        }
        void designBandpass (Biquad& f, double hz, double q, double sr) noexcept
        {
            const double w = 2.0 * kPi * clampd (hz, 1.0, 0.49 * sr) / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q);
            f.set (al, 0.0, -al, 1.0 + al, -2.0 * c, 1.0 - al);
        }
        void designNotch (Biquad& f, double hz, double q, double sr) noexcept
        {
            const double w = 2.0 * kPi * clampd (hz, 1.0, 0.49 * sr) / sr, c = std::cos (w), al = std::sin (w) / (2.0 * q);
            f.set (1.0, -2.0 * c, 1.0, 1.0 + al, -2.0 * c, 1.0 - al);
        }
        void designLowShelfListen (Biquad& f, double hz, double sr) noexcept { designLowpass (f, hz, 0.7071, sr); }

        /** Magnitude (linear) of a biquad's coefficients at a frequency. */
        [[nodiscard]] double biquadMag (const Biquad& f, double hz, double sr) noexcept
        {
            const double w = 2.0 * kPi * hz / sr;
            const double c1 = std::cos (w), s1 = std::sin (w), c2 = std::cos (2.0 * w), s2 = std::sin (2.0 * w);
            const double nr = f.b0 + f.b1 * c1 + f.b2 * c2, ni = -(f.b1 * s1 + f.b2 * s2);
            const double dr = 1.0 + f.a1 * c1 + f.a2 * c2, di = -(f.a1 * s1 + f.a2 * s2);
            return std::sqrt ((nr * nr + ni * ni) / std::max (1.0e-30, dr * dr + di * di));
        }

        // ------------------------------------------------------------------------------------------
        // Log-frequency analysis grid
        struct Grid
        {
            int n = 0;
            double fmin = 20.0, fmax = 20000.0, cpo = 20.0;     // cells per octave
            std::array<double, kMaxCells> f {};
            void init (int cells, double lo, double hi) noexcept
            {
                n = std::min (cells, kMaxCells);
                fmin = lo;
                fmax = std::max (hi, lo * 2.0);
                cpo = (n - 1) / std::log2 (fmax / fmin);
                for (int j = 0; j < n; ++j)
                    f[static_cast<size_t> (j)] = fmin * std::exp2 (j / cpo);
            }
            [[nodiscard]] double pos (double hz) const noexcept { return std::log2 (std::max (hz, 1.0) / fmin) * cpo; }
            [[nodiscard]] double sample (const double* a, double hz) const noexcept
            {
                const double p = clampd (pos (hz), 0.0, n - 1.0);
                const int i0 = std::min (n - 2, static_cast<int> (p));
                const double t = p - i0;
                return a[i0] * (1.0 - t) + a[i0 + 1] * t;
            }
        };

        /** Per-grid curves derived from the configuration. */
        struct Curves
        {
            std::array<double, kMaxCells> sensA {}, sensB {}, sensS {}, wnd {}, det {};
            std::array<double, kMaxCells> aAtt {}, aRel {};       // smoothing coefficients per hop
            std::array<int, kMaxCells> baseW {}, excl {}, kw {};  // baseline half width, exclusion, dilation half width (cells)
        };

        void buildCurves (const Cfg& c, const Grid& g, double sr, double dt, double binHz, Curves& out) noexcept
        {
            for (int j = 0; j < g.n; ++j)
            {
                const double hz = g.f[static_cast<size_t> (j)];
                out.sensA[static_cast<size_t> (j)] = sensTotal (c, hz, 0);
                out.sensB[static_cast<size_t> (j)] = sensTotal (c, hz, 1);
                out.sensS[static_cast<size_t> (j)] = std::max (out.sensA[static_cast<size_t> (j)], out.sensB[static_cast<size_t> (j)]);
                out.wnd[static_cast<size_t> (j)] = windowWeight (c, hz, sr);
                const double d = detailPctAt (c, hz) * 0.01;
                out.det[static_cast<size_t> (j)] = d;
                out.aAtt[static_cast<size_t> (j)] = 1.0 - std::exp (-dt / (attackMsEff (c, hz) * 0.001));
                out.aRel[static_cast<size_t> (j)] = 1.0 - std::exp (-dt / (releaseMsEff (c, hz) * 0.001));
                out.baseW[static_cast<size_t> (j)] = std::max (2, static_cast<int> (std::lround (g.cpo * (1.4 + (0.4 - 1.4) * d))));
                const double cellHz = hz * (std::exp2 (1.0 / g.cpo) - 1.0);
                const int lobe = binHz > 0.0 ? static_cast<int> (std::ceil (2.0 * binHz / cellHz)) : 0;   // cells spanned by +/-2 bins
                out.excl[static_cast<size_t> (j)] = std::max (1, std::max (std::min (10, lobe), static_cast<int> (std::lround (g.cpo * (0.25 + (0.07 - 0.25) * d)))));
                out.kw[static_cast<size_t> (j)] = std::max (g.cpo > 6.0 ? 1 : 0, static_cast<int> (std::lround (g.cpo * (0.9 + (0.05 - 0.9) * std::pow (d, 0.7)))));
            }
        }
    }

    namespace
    {
        // ------------------------------------------------------------------------------------------
        // Resonance detector: turns cell powers into a smoothed, capped cut (dB, >= 0) per cell and channel.
        class Detector
        {
        public:
            void init (const Grid* g) noexcept { grid = g; reset(); }

            void reset() noexcept
            {
                for (auto* a : { &pA, &pB, &kA, &kB, &lvA, &lvB, &lvS, &klA, &klB, &klS, &tgtA, &tgtB, &tgtS, &envA, &envB, &prevA, &prevB, &prevS, &tmp, &tmpA, &tmpB, &tmpS })
                    a->fill (0.0);
                for (auto& v : lvA) v = -120.0;
                for (auto& v : lvB) v = -120.0;
            }

            /** keyState: 0 internal, 1 external and active, 2 external but missing or silent. */
            void update (const double* powA, const double* powB, const double* kpowA, const double* kpowB,
                         int keyState, const Cfg& cfg, const Curves& cv, double dt, double tauAvg) noexcept
            {
                const int n = grid->n;
                const bool ext = keyState == 1;
                for (int j = 0; j < n; ++j)
                {
                    const auto u = static_cast<size_t> (j);
                    // slower averaging at low frequencies, where a cell holds few independent bins
                    const double aAvg = tauAvg > 0.0 ? 1.0 - std::exp (-dt / std::max (tauAvg, 3.0 / grid->f[u])) : 1.0;
                    pA[u] += aAvg * (powA[j] - pA[u]);
                    pB[u] += aAvg * (powB[j] - pB[u]);
                    lvA[u] = toDb (pA[u]);
                    lvB[u] = toDb (pB[u]);
                    lvS[u] = toDb (0.5 * (pA[u] + pB[u]));
                    if (ext)
                    {
                        // the key only has to say when and where it is active: a short, symmetric average follows it down as fast as up
                        const double aKey = 1.0 - std::exp (-dt / std::max (0.008, 1.5 / grid->f[u]));
                        kA[u] += aKey * (kpowA[j] - kA[u]);
                        kB[u] += aKey * (kpowB[j] - kB[u]);
                        klA[u] = toDb (kA[u]);
                        klB[u] = toDb (kB[u]);
                        klS[u] = toDb (0.5 * (kA[u] + kB[u]));
                    }
                }
                tgtA.fill (0.0);
                tgtB.fill (0.0);
                const double depth = cfg.depth;
                const bool active = depth > 0.0 && keyState != 2;
                if (active)
                {
                    const double link = cfg.link;
                    const bool needOwn = link < 0.9999, needShared = link > 0.0001;
                    const double* kS = ext ? klS.data() : nullptr;
                    if (needOwn)
                    {
                        stream (lvA.data(), ext ? klA.data() : nullptr, cv.sensA.data(), tmpA.data(), prevA.data(), cfg, cv);
                        stream (lvB.data(), ext ? klB.data() : nullptr, cv.sensB.data(), tmpB.data(), prevB.data(), cfg, cv);
                    }
                    if (needShared)
                        stream (lvS.data(), kS, cv.sensS.data(), tmpS.data(), prevS.data(), cfg, cv);
                    for (int j = 0; j < n; ++j)
                    {
                        const auto u = static_cast<size_t> (j);
                        const double a = needOwn ? tmpA[u] : 0.0, b = needOwn ? tmpB[u] : 0.0, s = needShared ? tmpS[u] : 0.0;
                        tgtA[u] = (1.0 - link) * a + link * s;
                        tgtB[u] = (1.0 - link) * b + link * s;
                    }
                }
                const double fA = cfg.focus > 0.0 ? 1.0 - cfg.focus : 1.0, fB = cfg.focus < 0.0 ? 1.0 + cfg.focus : 1.0;
                const double cap = cfg.maxCutDb > 0.0 ? cfg.maxCutDb : kSafetyCutDb;
                for (int j = 0; j < n; ++j)
                {
                    const auto u = static_cast<size_t> (j);
                    const double ta = tgtA[u] * cv.wnd[u] * fA, tb = tgtB[u] * cv.wnd[u] * fB;
                    tgtA[u] = ta;
                    tgtB[u] = tb;
                    if (depth <= 0.0)
                    {
                        envA[u] = 0.0;
                        envB[u] = 0.0;
                        continue;
                    }
                    envA[u] += (ta > envA[u] ? cv.aAtt[u] : cv.aRel[u]) * (ta - envA[u]);
                    envB[u] += (tb > envB[u] ? cv.aAtt[u] : cv.aRel[u]) * (tb - envB[u]);
                    if (envA[u] < 5.0e-4 && ta < 5.0e-4) envA[u] = 0.0;
                    if (envB[u] < 5.0e-4 && tb < 5.0e-4) envB[u] = 0.0;
                    envA[u] = std::min (envA[u], cap);
                    envB[u] = std::min (envB[u], cap);
                }
            }

            void setCuts (const double* a, const double* b) noexcept
            {
                for (int j = 0; j < grid->n; ++j)
                {
                    envA[static_cast<size_t> (j)] = a[j];
                    envB[static_cast<size_t> (j)] = b[j];
                }
            }

            [[nodiscard]] const double* cutA() const noexcept { return envA.data(); }
            [[nodiscard]] const double* cutB() const noexcept { return envB.data(); }
            [[nodiscard]] const double* levelA() const noexcept { return lvA.data(); }
            [[nodiscard]] const double* levelB() const noexcept { return lvB.data(); }

        private:
            void stream (const double* L, const double* KL, const double* sens, double* out, double* prevP,
                         const Cfg& cfg, const Curves& cv) noexcept
            {
                const int n = grid->n;
                const double depth = cfg.depth;
                const double thrScale = grid->cpo < 6.0 ? 0.55 : 1.0;      // the coarse tracking grid sees less prominence per cell
                double lmax = -200.0;
                for (int j = 0; j < n; ++j)
                    lmax = std::max (lmax, L[j]);
                if (KL == nullptr)
                {
                    pre[0] = 0.0;
                    for (int j = 0; j < n; ++j)
                        pre[static_cast<size_t> (j) + 1] = pre[static_cast<size_t> (j)] + clampd (L[j], -120.0, 12.0);
                    const double gateLevel = std::max (-100.0, lmax - 70.0);
                    for (int j = 0; j < n; ++j)
                    {
                        const auto u = static_cast<size_t> (j);
                        const int ex = cv.excl[u];
                        const int wc = std::max (cv.baseW[u], ex + 3);
                        const int l0 = std::max (0, j - wc), l1 = j - ex - 1;      // left range [l0, l1]
                        const int r0 = j + ex + 1, r1 = std::min (n - 1, j + wc);    // right range [r0, r1]
                        double sum = 0.0;
                        int cnt = 0;
                        if (l1 >= l0) { sum += pre[static_cast<size_t> (l1) + 1] - pre[static_cast<size_t> (l0)]; cnt += l1 - l0 + 1; }
                        if (r1 >= r0) { sum += pre[static_cast<size_t> (r1) + 1] - pre[static_cast<size_t> (r0)]; cnt += r1 - r0 + 1; }
                        const double baseline = cnt > 0 ? sum / cnt : L[j];
                        const double p = L[j] - baseline;
                        const double gate = clampd ((L[j] - gateLevel) / 12.0, 0.0, 1.0);
                        const double pe = p + sens[j];
                        double thr, k, onset = 0.0;
                        if (cfg.hard)
                        {
                            const double lv = clampd ((L[j] + 70.0) / 60.0, 0.0, 1.0);
                            thr = kHardThreshold * (1.25 - 0.75 * lv);
                            k = 1.5;
                            onset = clampd ((p - prevP[j]) / 6.0, 0.0, 1.0) * 0.6;
                        }
                        else
                        {
                            thr = kSoftThreshold;
                            k = 1.0;
                        }
                        thr += (1.0 - cv.det[u]) * 3.0;
                        thr *= thrScale;
                        prevP[j] = p;
                        out[j] = std::min (kSafetyCutDb, std::max (0.0, pe - thr) * k * (1.0 + onset) * gate * depth);
                    }
                }
                else
                {
                    double kmax = -200.0;
                    for (int j = 0; j < n; ++j)
                        kmax = std::max (kmax, KL[j]);
                    const double levelK = clampd ((kmax + 70.0) / 10.0, 0.0, 1.0);
                    const double levelP = clampd ((lmax + 90.0) / 10.0, 0.0, 1.0);
                    const double k = cfg.hard ? 1.4 : 1.0;
                    for (int j = 0; j < n; ++j)
                    {
                        const double act = clampd ((KL[j] - (kmax - 30.0)) / 15.0, 0.0, 1.0) * levelK;
                        const double pres = clampd ((L[j] - (lmax - 60.0)) / 12.0, 0.0, 1.0) * levelP;
                        const double f = clampd (dbToLin (sens[j]), 0.25, 4.0);
                        out[j] = std::min (kSafetyCutDb, depth * 10.0 * k * act * pres * f);
                    }
                }
                // Triangular-weighted dilation: spreads each cut over its neighbourhood without making it shallower.
                for (int j = 0; j < n; ++j)
                    tmp[static_cast<size_t> (j)] = out[j];
                for (int j = 0; j < n; ++j)
                {
                    const int kw = cv.kw[static_cast<size_t> (j)];
                    double best = tmp[static_cast<size_t> (j)];
                    for (int i = 1; i <= kw; ++i)
                    {
                        const double w = 1.0 - static_cast<double> (i) / (kw + 1);
                        if (j - i >= 0) best = std::max (best, tmp[static_cast<size_t> (j - i)] * w);
                        if (j + i < n)  best = std::max (best, tmp[static_cast<size_t> (j + i)] * w);
                    }
                    out[j] = best;
                }
            }

        public:
            static constexpr double kSoftThreshold = 5.0;
            static constexpr double kHardThreshold = 3.5;

        private:
            const Grid* grid = nullptr;
            std::array<double, kMaxCells> pA {}, pB {}, kA {}, kB {}, lvA {}, lvB {}, lvS {}, klA {}, klB {}, klS {};
            std::array<double, kMaxCells> tgtA {}, tgtB {}, tgtS {}, envA {}, envB {}, prevA {}, prevB {}, prevS {}, tmp {};
            std::array<double, kMaxCells> tmpA {}, tmpB {}, tmpS {};
            std::array<double, kMaxCells + 1> pre {};
        };

        // ------------------------------------------------------------------------------------------
        // What an engine shows the editor, in its own grid.
        struct Display
        {
            const Grid* grid = nullptr;
            const double* levelA = nullptr;
            const double* levelB = nullptr;
            const double* cutA = nullptr;
            const double* cutB = nullptr;
            const double* sens = nullptr;
        };

        struct Aligned
        {
            float dryL = 0.0f, dryR = 0.0f, wetL = 0.0f, wetR = 0.0f, keyL = 0.0f, keyR = 0.0f;
        };
    }

    namespace
    {
        // ------------------------------------------------------------------------------------------
        // Spectral path: exact COLA square-root Hann WOLA with a decimated low-band sub-analyzer.
        class SpectralEngine
        {
        public:
            void prepare (double sampleRate)
            {
                sr = sampleRate;
                N = frameSizeFor (sr);
                fft.init (N);
                nBins = N / 2 + 1;
                binHz = sr / N;
                lowBinHz = sr / 4.0 / N;
                grid.init (kSpecCells, kGridMinHz, std::min (20000.0, 0.45 * sr));
                det.init (&grid);

                win.assign (static_cast<size_t> (N), 0.0);
                winLow.assign (static_cast<size_t> (N), 0.0);
                double sw = 0.0, swl = 0.0;
                for (int i = 0; i < N; ++i)
                {
                    win[static_cast<size_t> (i)] = std::sin (kPi * i / N);                 // sqrt of the periodic Hann window
                    winLow[static_cast<size_t> (i)] = 0.5 - 0.5 * std::cos (2.0 * kPi * i / N);
                    sw += win[static_cast<size_t> (i)];
                    swl += winLow[static_cast<size_t> (i)];
                }
                ampMain = 2.0 / sw;
                ampLow = 2.0 / swl;
                for (auto* v : { &inA, &inB, &kinA, &kinB, &accA, &accB, &dryL, &dryR, &keyL, &keyR, &lowA, &lowB, &lowKA, &lowKB,
                                 &re, &im, &fifoA, &fifoB, &gA, &gB, &logA, &logB })
                    v->assign (static_cast<size_t> (N), 0.0);
                for (auto* v : { &xAr, &xAi, &xBr, &xBi, &kAr, &kAi, &kBr, &kBi, &pa, &pb, &pka, &pkb, &hAr, &hAi, &hBr, &hBi })
                    v->assign (static_cast<size_t> (nBins), 0.0);
                for (auto* v : { &lowPa, &lowPb, &lowPka, &lowPkb, &tAr, &tAi, &tBr, &tBi })
                    v->assign (static_cast<size_t> (nBins), 0.0);

                // cell -> bin maps (main and low analyzers)
                buildCellMap (binHz, cellLo, cellHi, cellT);
                buildCellMap (lowBinHz, lowCellLo, lowCellHi, lowCellT);
                wLow.assign (static_cast<size_t> (grid.n), 0.0);
                for (int j = 0; j < grid.n; ++j)
                {
                    const double f = grid.f[static_cast<size_t> (j)];
                    wLow[static_cast<size_t> (j)] = f <= 300.0 ? 1.0 : (f >= 500.0 ? 0.0 : (500.0 - f) / 200.0);
                }
                // bin -> cell interpolation map
                binCell.assign (static_cast<size_t> (nBins), -1);
                binFrac.assign (static_cast<size_t> (nBins), 0.0);
                for (int k = 1; k < nBins; ++k)
                {
                    const double f = k * binHz;
                    if (f < grid.fmin || f > grid.fmax)
                        continue;
                    const double p = clampd (grid.pos (f), 0.0, grid.n - 1.0);
                    const int c0 = std::min (grid.n - 2, static_cast<int> (p));
                    binCell[static_cast<size_t> (k)] = c0;
                    binFrac[static_cast<size_t> (k)] = p - c0;
                }
                // Anti-alias low-pass for the 4x decimator: 8th order Butterworth at 3.75 % of the sample rate.
                static constexpr double qs[4] { 0.5097955791, 0.6013448869, 0.9000540420, 2.5629154477 };
                for (auto& ch : dec)
                    for (int s = 0; s < 4; ++s)
                        designLowpass (ch[static_cast<size_t> (s)], 0.0375 * sr, qs[s], sr);
                setQuality (0, false);
                reset();
            }

            void setQuality (int quality, bool linear) noexcept
            {
                hop = hopFor (N, static_cast<Quality> (std::clamp (quality, 0, 2)));
                linearPhase = linear;
                dt = static_cast<double> (hop) / sr;
                curvesValid = false;
            }

            void reset() noexcept
            {
                for (auto* v : { &inA, &inB, &kinA, &kinB, &accA, &accB, &dryL, &dryR, &keyL, &keyR, &lowA, &lowB, &lowKA, &lowKB, &fifoA, &fifoB })
                    std::fill (v->begin(), v->end(), 0.0);
                for (auto& ch : dec)
                    for (auto& b : ch)
                        b.clear();
                w = 0; lowW = 0; hopCount = 0; fifoPos = 0; ringPos = 0; decCount = 0;
                det.reset();
                curvesValid = false;
                keyState = 0;
            }

            [[nodiscard]] int latency() const noexcept { return N; }

            void configure (const Cfg& c) noexcept
            {
                cfg = c;
                curvesValid = false;
            }

            void setKeyState (int s) noexcept { keyState = s; }

            void setFrozen (double hz, double cutDb, double widthOct) noexcept
            {
                frozenHz = hz; frozenCut = cutDb; frozenWidth = widthOct;
            }

            Aligned processSample (float inLf, float inRf, float kLf, float kRf, bool keyOn) noexcept
            {
                const double s2 = std::numbers::sqrt2 * 0.5;
                const double l = inLf, r = inRf;
                const double a = cfg.ms ? (l + r) * s2 : l;
                const double b = cfg.ms ? (l - r) * s2 : r;
                double ka = 0.0, kb = 0.0;
                if (keyOn)
                {
                    ka = cfg.ms ? (static_cast<double> (kLf) + kRf) * s2 : kLf;
                    kb = cfg.ms ? (static_cast<double> (kLf) - kRf) * s2 : kRf;
                }
                Aligned o;
                // delay-aligned dry and key (exactly N samples)
                const auto rp = static_cast<size_t> (ringPos);
                o.dryL = static_cast<float> (dryL[rp]); o.dryR = static_cast<float> (dryR[rp]);
                o.keyL = static_cast<float> (keyL[rp]); o.keyR = static_cast<float> (keyR[rp]);
                dryL[rp] = l; dryR[rp] = r; keyL[rp] = keyOn ? kLf : 0.0f; keyR[rp] = keyOn ? kRf : 0.0f;
                ringPos = (ringPos + 1) & (N - 1);

                // frame input
                inA[static_cast<size_t> (w)] = a; inB[static_cast<size_t> (w)] = b;
                kinA[static_cast<size_t> (w)] = ka; kinB[static_cast<size_t> (w)] = kb;
                w = (w + 1) & (N - 1);

                // low band: decimated by 4 after an anti-alias filter
                double da = a, db = b, dka = ka, dkb = kb;
                for (int s = 0; s < 4; ++s)
                {
                    da = dec[0][static_cast<size_t> (s)].tick (da);
                    db = dec[1][static_cast<size_t> (s)].tick (db);
                    if (keyOn)
                    {
                        dka = dec[2][static_cast<size_t> (s)].tick (dka);
                        dkb = dec[3][static_cast<size_t> (s)].tick (dkb);
                    }
                }
                if ((decCount++ & 3) == 0)
                {
                    lowA[static_cast<size_t> (lowW)] = da; lowB[static_cast<size_t> (lowW)] = db;
                    lowKA[static_cast<size_t> (lowW)] = dka; lowKB[static_cast<size_t> (lowW)] = dkb;
                    lowW = (lowW + 1) & (N - 1);
                }

                // wet output of the previous frames
                const double wa = fifoA[static_cast<size_t> (fifoPos)], wb = fifoB[static_cast<size_t> (fifoPos)];
                ++fifoPos;
                if (++hopCount >= hop)
                {
                    processFrame (keyOn);
                    hopCount = 0;
                    fifoPos = 0;
                }
                if (cfg.ms)
                {
                    o.wetL = static_cast<float> ((wa + wb) * s2);
                    o.wetR = static_cast<float> ((wa - wb) * s2);
                }
                else
                {
                    o.wetL = static_cast<float> (wa);
                    o.wetR = static_cast<float> (wb);
                }
                return o;
            }

            [[nodiscard]] Display display() const noexcept
            {
                Display d;
                d.grid = &grid;
                d.levelA = det.levelA();
                d.levelB = det.levelB();
                d.cutA = det.cutA();
                d.cutB = det.cutB();
                d.sens = curves.sensS.data();
                return d;
            }
            [[nodiscard]] double deepestCut() const noexcept
            {
                double m = 0.0;
                for (int j = 0; j < grid.n; ++j)
                    m = std::max ({ m, det.cutA()[j], det.cutB()[j] });
                return m;
            }

        private:
            void buildCellMap (double bHz, std::vector<int>& lo, std::vector<int>& hi, std::vector<double>& t) const
            {
                lo.assign (static_cast<size_t> (grid.n), 0);
                hi.assign (static_cast<size_t> (grid.n), -1);
                t.assign (static_cast<size_t> (grid.n), 0.0);
                const double halfCell = std::exp2 (0.5 / grid.cpo);
                for (int j = 0; j < grid.n; ++j)
                {
                    const double f = grid.f[static_cast<size_t> (j)];
                    const int k0 = static_cast<int> (std::ceil (f / halfCell / bHz));
                    const int k1 = static_cast<int> (std::ceil (f * halfCell / bHz)) - 1;
                    if (k1 >= k0)
                    {
                        lo[static_cast<size_t> (j)] = std::max (1, k0);
                        hi[static_cast<size_t> (j)] = std::min (nBins - 1, k1);
                    }
                    else
                    {
                        const double kf = f / bHz;
                        const int kk = std::clamp (static_cast<int> (kf), 1, nBins - 2);
                        lo[static_cast<size_t> (j)] = kk;
                        hi[static_cast<size_t> (j)] = -1;      // interpolation marker
                        t[static_cast<size_t> (j)] = clampd (kf - kk, 0.0, 1.0);
                    }
                    // Cells above this analyzer's range (the decimated low band only reaches sample rate / 8) are never read,
                    // but their indexes must still stay inside the spectrum.
                    if (lo[static_cast<size_t> (j)] > nBins - 2)
                    {
                        lo[static_cast<size_t> (j)] = nBins - 2;
                        hi[static_cast<size_t> (j)] = -1;
                        t[static_cast<size_t> (j)] = 1.0;
                    }
                    else if (hi[static_cast<size_t> (j)] >= lo[static_cast<size_t> (j)] && hi[static_cast<size_t> (j)] > nBins - 1)
                        hi[static_cast<size_t> (j)] = nBins - 1;
                }
            }

            void cellPowers (const std::vector<double>& pw, const std::vector<int>& lo, const std::vector<int>& hi,
                             const std::vector<double>& t, double* out) const noexcept
            {
                for (int j = 0; j < grid.n; ++j)
                {
                    const auto u = static_cast<size_t> (j);
                    if (hi[u] >= lo[u])
                    {
                        double s = 0.0;
                        for (int k = lo[u]; k <= hi[u]; ++k)
                            s += pw[static_cast<size_t> (k)];
                        out[j] = s / (hi[u] - lo[u] + 1);
                    }
                    else
                    {
                        const auto k = static_cast<size_t> (lo[u]);
                        out[j] = pw[k] * (1.0 - t[u]) + pw[k + 1] * t[u];
                    }
                }
            }

            /** Forward FFT of two real sequences taken from rings (oldest first), windowed; fills the packed spectra. */
            void analyse (const std::vector<double>& ringA, const std::vector<double>& ringB, int oldest, const std::vector<double>& window,
                          std::vector<double>& ar, std::vector<double>& ai, std::vector<double>& br, std::vector<double>& bi) noexcept
            {
                for (int i = 0; i < N; ++i)
                {
                    const auto idx = static_cast<size_t> ((oldest + i) & (N - 1));
                    re[static_cast<size_t> (i)] = window[static_cast<size_t> (i)] * ringA[idx];
                    im[static_cast<size_t> (i)] = window[static_cast<size_t> (i)] * ringB[idx];
                }
                fft.transform (re.data(), im.data(), false);
                for (int k = 0; k < nBins; ++k)
                {
                    const auto k2 = static_cast<size_t> ((N - k) & (N - 1));
                    const auto ku = static_cast<size_t> (k);
                    ar[ku] = 0.5 * (re[ku] + re[k2]);
                    ai[ku] = 0.5 * (im[ku] - im[k2]);
                    br[ku] = 0.5 * (im[ku] + im[k2]);
                    bi[ku] = -0.5 * (re[ku] - re[k2]);
                }
            }

            void processFrame (bool keyOn) noexcept
            {
                const double an2 = ampMain * ampMain, al2 = ampLow * ampLow;
                // --- main analysis
                analyse (inA, inB, w, win, xAr, xAi, xBr, xBi);
                for (int k = 0; k < nBins; ++k)
                {
                    const auto u = static_cast<size_t> (k);
                    pa[u] = (xAr[u] * xAr[u] + xAi[u] * xAi[u]) * an2;
                    pb[u] = (xBr[u] * xBr[u] + xBi[u] * xBi[u]) * an2;
                }
                cellPowers (pa, cellLo, cellHi, cellT, cellA.data());
                cellPowers (pb, cellLo, cellHi, cellT, cellB.data());
                // --- low-band analysis (4x decimated, real 11.7 Hz spacing)
                analyse (lowA, lowB, lowW, winLow, tAr, tAi, tBr, tBi);
                for (int k = 0; k < nBins; ++k)
                {
                    const auto u = static_cast<size_t> (k);
                    lowPa[u] = (tAr[u] * tAr[u] + tAi[u] * tAi[u]) * al2;
                    lowPb[u] = (tBr[u] * tBr[u] + tBi[u] * tBi[u]) * al2;
                }
                cellPowers (lowPa, lowCellLo, lowCellHi, lowCellT, lowCellA.data());
                cellPowers (lowPb, lowCellLo, lowCellHi, lowCellT, lowCellB.data());
                mergeLow (cellA.data(), lowCellA.data());
                mergeLow (cellB.data(), lowCellB.data());
                if (keyOn)
                {
                    analyse (kinA, kinB, w, win, kAr, kAi, kBr, kBi);
                    for (int k = 0; k < nBins; ++k)
                    {
                        const auto u = static_cast<size_t> (k);
                        pka[u] = (kAr[u] * kAr[u] + kAi[u] * kAi[u]) * an2;
                        pkb[u] = (kBr[u] * kBr[u] + kBi[u] * kBi[u]) * an2;
                    }
                    cellPowers (pka, cellLo, cellHi, cellT, keyCellA.data());
                    cellPowers (pkb, cellLo, cellHi, cellT, keyCellB.data());
                    analyse (lowKA, lowKB, lowW, winLow, tAr, tAi, tBr, tBi);
                    for (int k = 0; k < nBins; ++k)
                    {
                        const auto u = static_cast<size_t> (k);
                        lowPka[u] = (tAr[u] * tAr[u] + tAi[u] * tAi[u]) * al2;
                        lowPkb[u] = (tBr[u] * tBr[u] + tBi[u] * tBi[u]) * al2;
                    }
                    cellPowers (lowPka, lowCellLo, lowCellHi, lowCellT, lowCellA.data());
                    cellPowers (lowPkb, lowCellLo, lowCellHi, lowCellT, lowCellB.data());
                    mergeLow (keyCellA.data(), lowCellA.data());
                    mergeLow (keyCellB.data(), lowCellB.data());
                }
                else
                {
                    std::fill (keyCellA.begin(), keyCellA.end(), 0.0);
                    std::fill (keyCellB.begin(), keyCellB.end(), 0.0);
                }

                if (! curvesValid)
                {
                    buildCurves (cfg, grid, sr, dt, binHz, curves);
                    curvesValid = true;
                }
                // --- detection
                det.update (cellA.data(), cellB.data(), keyCellA.data(), keyCellB.data(), keyState, cfg, curves, dt, 0.030);
                if (frozenCut > 0.0)
                {
                    const double sigma = std::max (0.02, frozenWidth) / 2.3548;
                    for (int j = 0; j < grid.n; ++j)
                    {
                        const double x = std::log2 (grid.f[static_cast<size_t> (j)] / frozenHz) / sigma;
                        frozenCurve[static_cast<size_t> (j)] = frozenCut * std::exp (-0.5 * x * x);
                    }
                    det.setCuts (frozenCurve.data(), frozenCurve.data());
                }

                // --- gains
                const double* cutA = det.cutA();
                const double* cutB = det.cutB();
                double maxA = 0.0, maxB = 0.0;
                for (int j = 0; j < grid.n; ++j)
                {
                    maxA = std::max (maxA, cutA[j]);
                    maxB = std::max (maxB, cutB[j]);
                }
                const bool identity = maxA < 1.0e-9 && maxB < 1.0e-9;
                const double scale = 2.0 * hop / N;
                if (identity)
                {
                    for (int i = 0; i < N; ++i)
                    {
                        const auto idx = static_cast<size_t> ((w + i) & (N - 1));
                        const double ww = win[static_cast<size_t> (i)] * win[static_cast<size_t> (i)] * scale;
                        accA[static_cast<size_t> (i)] += ww * inA[idx];
                        accB[static_cast<size_t> (i)] += ww * inB[idx];
                    }
                }
                else
                {
                    const double k = kLn10 / 20.0;
                    for (int kk = 0; kk < nBins; ++kk)
                    {
                        const auto u = static_cast<size_t> (kk);
                        double ca = 0.0, cb = 0.0;
                        const int c0 = binCell[u];
                        if (c0 >= 0)
                        {
                            const double t = binFrac[u];
                            ca = cutA[c0] * (1.0 - t) + cutA[c0 + 1] * t;
                            cb = cutB[c0] * (1.0 - t) + cutB[c0 + 1] * t;
                        }
                        logA[u] = -ca * k;
                        logB[u] = -cb * k;
                        gA[u] = std::exp (logA[u]);
                        gB[u] = std::exp (logB[u]);
                    }
                    if (! linearPhase)
                        minimumPhase();
                    else
                        for (int kk = 0; kk < nBins; ++kk)
                        {
                            const auto u = static_cast<size_t> (kk);
                            hAr[u] = gA[u]; hAi[u] = 0.0; hBr[u] = gB[u]; hBi[u] = 0.0;
                        }
                    // apply the gains and go back to the time domain
                    for (int kk = 0; kk < nBins; ++kk)
                    {
                        const auto u = static_cast<size_t> (kk);
                        const double yAr = xAr[u] * hAr[u] - xAi[u] * hAi[u], yAi = xAr[u] * hAi[u] + xAi[u] * hAr[u];
                        const double yBr = xBr[u] * hBr[u] - xBi[u] * hBi[u], yBi = xBr[u] * hBi[u] + xBi[u] * hBr[u];
                        re[u] = yAr - yBi;
                        im[u] = yAi + yBr;
                        if (kk > 0 && kk < N / 2)
                        {
                            const auto m = static_cast<size_t> (N - kk);
                            re[m] = yAr + yBi;
                            im[m] = -yAi + yBr;
                        }
                    }
                    fft.transform (re.data(), im.data(), true);
                    for (int i = 0; i < N; ++i)
                    {
                        const double ww = win[static_cast<size_t> (i)] * scale;
                        accA[static_cast<size_t> (i)] += ww * re[static_cast<size_t> (i)];
                        accB[static_cast<size_t> (i)] += ww * im[static_cast<size_t> (i)];
                    }
                }
                // --- emit one hop and slide the accumulators
                for (int i = 0; i < hop; ++i)
                {
                    fifoA[static_cast<size_t> (i)] = accA[static_cast<size_t> (i)];
                    fifoB[static_cast<size_t> (i)] = accB[static_cast<size_t> (i)];
                }
                std::memmove (accA.data(), accA.data() + hop, sizeof (double) * static_cast<size_t> (N - hop));
                std::memmove (accB.data(), accB.data() + hop, sizeof (double) * static_cast<size_t> (N - hop));
                std::fill (accA.begin() + (N - hop), accA.end(), 0.0);
                std::fill (accB.begin() + (N - hop), accB.end(), 0.0);
            }

            void mergeLow (double* main, const double* low) const noexcept
            {
                for (int j = 0; j < grid.n; ++j)
                {
                    const double wl = wLow[static_cast<size_t> (j)];
                    if (wl > 0.0)
                        main[j] = wl * 4.0 * low[j] + (1.0 - wl) * main[j];   // x4: same noise density as the coarse bins
                }
            }

            /** Real-cepstrum causal (minimum-phase) realisation of the two real gain masks (packed in one FFT). */
            void minimumPhase() noexcept
            {
                for (int k = 0; k < nBins; ++k)
                {
                    const auto u = static_cast<size_t> (k);
                    re[u] = logA[u];
                    im[u] = logB[u];
                    if (k > 0 && k < N / 2)
                    {
                        re[static_cast<size_t> (N - k)] = logA[u];
                        im[static_cast<size_t> (N - k)] = logB[u];
                    }
                }
                fft.transform (re.data(), im.data(), true);          // real cepstra of both channels
                for (int n = 1; n < N / 2; ++n)
                {
                    re[static_cast<size_t> (n)] *= 2.0;
                    im[static_cast<size_t> (n)] *= 2.0;
                }
                for (int n = N / 2 + 1; n < N; ++n)
                    re[static_cast<size_t> (n)] = im[static_cast<size_t> (n)] = 0.0;
                fft.transform (re.data(), im.data(), false);
                for (int k = 0; k < nBins; ++k)
                {
                    const auto u = static_cast<size_t> (k);
                    const auto k2 = static_cast<size_t> ((N - k) & (N - 1));
                    const double sAi = 0.5 * (im[u] - im[k2]);
                    const double sBi = -0.5 * (re[u] - re[k2]);
                    const bool edge = k == 0 || k == N / 2;
                    const double thA = edge ? 0.0 : sAi, thB = edge ? 0.0 : sBi;
                    hAr[u] = gA[u] * std::cos (thA); hAi[u] = gA[u] * std::sin (thA);
                    hBr[u] = gB[u] * std::cos (thB); hBi[u] = gB[u] * std::sin (thB);
                }
            }

            double sr = 48000.0, binHz = 46.875, lowBinHz = 11.71875;
            int N = 1024, nBins = 513, hop = 256;
            bool linearPhase = false;
            double dt = 0.005333;
            Fft fft;
            Grid grid;
            Curves curves;
            bool curvesValid = false;
            Cfg cfg;
            Detector det;
            int keyState = 0;
            double ampMain = 0.0, ampLow = 0.0;
            std::vector<double> win, winLow;
            std::vector<double> inA, inB, kinA, kinB, accA, accB, dryL, dryR, keyL, keyR, lowA, lowB, lowKA, lowKB;
            std::vector<double> re, im, fifoA, fifoB, gA, gB, logA, logB;
            std::vector<double> xAr, xAi, xBr, xBi, kAr, kAi, kBr, kBi, pa, pb, pka, pkb, hAr, hAi, hBr, hBi;
            std::vector<double> tAr, tAi, tBr, tBi;
            std::vector<double> lowPa, lowPb, lowPka, lowPkb;
            std::vector<int> cellLo, cellHi, lowCellLo, lowCellHi, binCell;
            std::vector<double> cellT, lowCellT, wLow, binFrac;
            std::array<double, kMaxCells> cellA {}, cellB {}, keyCellA {}, keyCellB {}, lowCellA {}, lowCellB {}, frozenCurve {};
            std::array<std::array<Biquad, 4>, 4> dec {};
            int w = 0, lowW = 0, hopCount = 0, fifoPos = 0, ringPos = 0, decCount = 0;
            double frozenHz = 1000.0, frozenCut = 0.0, frozenWidth = 0.5;
        };
    }

    namespace
    {
        // ------------------------------------------------------------------------------------------
        // Zero-latency tracking path: causal band-pass detector bank steering dynamic peaking cuts.
        class TrackingEngine
        {
        public:
            void prepare (double sampleRate)
            {
                sr = sampleRate;
                grid.init (kLlCells, kLlMinHz, std::min (18000.0, 0.42 * sr));
                det.init (&grid);
                chunk = sr <= 50000.0 ? 16 : (sr <= 100000.0 ? 32 : 64);
                dt = static_cast<double> (chunk) / sr;
                qCell = 3.6;
                for (int j = 0; j < kLlCells; ++j)
                {
                    const double f = grid.f[static_cast<size_t> (j)];
                    for (int c = 0; c < 4; ++c)
                        designBandpass (bp[static_cast<size_t> (c)][static_cast<size_t> (j)], f, qCell, sr);
                    const double tau = clampd (3.0 / f, 0.008, 0.05);
                    envA[static_cast<size_t> (j)] = 1.0 - std::exp (-1.0 / (tau * sr));
                    const double w0 = 2.0 * kPi * f / sr;
                    cosW[static_cast<size_t> (j)] = std::cos (w0);
                    alpha[static_cast<size_t> (j)] = std::sin (w0) / (2.0 * qCell);
                }
                // how much a cut in one cell leaks into its neighbours (cascade of peaking filters)
                const double ratio = std::pow (grid.fmax / grid.fmin, 1.0 / (kLlCells - 1));
                for (int d = 0; d < 4; ++d)
                {
                    Biquad t;
                    peaking (t, 1000.0, -1.0, sr);
                    const double mag = biquadMag (t, 1000.0 * std::pow (ratio, d), sr);
                    leak[static_cast<size_t> (d)] = d == 0 ? 1.0 : std::max (0.0, -20.0 * std::log10 (mag));
                }
                reset();
            }

            void reset() noexcept
            {
                for (auto& ch : bp)
                    for (auto& b : ch)
                        b.clear();
                for (auto& ch : cutF)
                    for (auto& b : ch)
                        b = Biquad {};
                for (auto* a : { &powA, &powB, &powKA, &powKB, &cutDbA, &cutDbB, &frozen })
                    a->fill (0.0);
                for (auto* a : { &pA, &pB, &pKA, &pKB })
                    a->fill (0.0);
                activeA.fill (false);
                activeB.fill (false);
                counter = 0;
                det.reset();
                curvesValid = false;
                keyState = 0;
            }

            void configure (const Cfg& c) noexcept { cfg = c; curvesValid = false; }
            void setKeyState (int s) noexcept { keyState = s; }
            void setFrozen (double hz, double cutDb, double widthOct) noexcept { frozenHz = hz; frozenCut = cutDb; frozenWidth = widthOct; }
            [[nodiscard]] int latency() const noexcept { return 0; }

            Aligned processSample (float inLf, float inRf, float kLf, float kRf, bool keyOn) noexcept
            {
                const double s2 = std::numbers::sqrt2 * 0.5;
                const double l = inLf, r = inRf;
                double a = cfg.ms ? (l + r) * s2 : l;
                double b = cfg.ms ? (l - r) * s2 : r;
                double ka = 0.0, kb = 0.0;
                if (keyOn)
                {
                    ka = cfg.ms ? (static_cast<double> (kLf) + kRf) * s2 : kLf;
                    kb = cfg.ms ? (static_cast<double> (kLf) - kRf) * s2 : kRf;
                }
                const double a0 = a, b0 = b;
                for (int j = 0; j < kLlCells; ++j)
                {
                    const auto u = static_cast<size_t> (j);
                    const double ya = bp[0][u].tick (a0), yb = bp[1][u].tick (b0);
                    pA[u] += envA[u] * (ya * ya - pA[u]);
                    pB[u] += envA[u] * (yb * yb - pB[u]);
                    if (keyOn)
                    {
                        const double yka = bp[2][u].tick (ka), ykb = bp[3][u].tick (kb);
                        pKA[u] += envA[u] * (yka * yka - pKA[u]);
                        pKB[u] += envA[u] * (ykb * ykb - pKB[u]);
                    }
                    if (activeA[u]) a = cutF[0][u].tick (a);
                    if (activeB[u]) b = cutF[1][u].tick (b);
                }
                Aligned o;
                o.dryL = inLf; o.dryR = inRf;
                o.keyL = keyOn ? kLf : 0.0f; o.keyR = keyOn ? kRf : 0.0f;
                if (cfg.ms)
                {
                    o.wetL = static_cast<float> ((a + b) * s2);
                    o.wetR = static_cast<float> ((a - b) * s2);
                }
                else
                {
                    o.wetL = static_cast<float> (a);
                    o.wetR = static_cast<float> (b);
                }
                if (++counter >= chunk)
                {
                    counter = 0;
                    updateChunk (keyOn);
                }
                return o;
            }

            [[nodiscard]] Display display() const noexcept
            {
                Display d;
                d.grid = &grid;
                d.levelA = det.levelA();
                d.levelB = det.levelB();
                d.cutA = cutDbA.data();
                d.cutB = cutDbB.data();
                d.sens = curves.sensS.data();
                return d;
            }
            [[nodiscard]] double deepestCut() const noexcept
            {
                double m = 0.0;
                for (int j = 0; j < kLlCells; ++j)
                    m = std::max ({ m, cutDbA[static_cast<size_t> (j)], cutDbB[static_cast<size_t> (j)] });
                return m;
            }

        private:
            void peaking (Biquad& f, double hz, double gainDb, double rate) const noexcept
            {
                const double w0 = 2.0 * kPi * hz / rate, c = std::cos (w0), al = std::sin (w0) / (2.0 * qCell);
                const double A = std::exp (gainDb * (kLn10 / 40.0));
                f.set (1.0 + al * A, -2.0 * c, 1.0 - al * A, 1.0 + al / A, -2.0 * c, 1.0 - al / A);
            }

            void updateChunk (bool keyOn) noexcept
            {
                if (! curvesValid)
                {
                    buildCurves (cfg, grid, sr, dt, 0.0, curves);
                    curvesValid = true;
                }
                for (int j = 0; j < kLlCells; ++j)
                {
                    const auto u = static_cast<size_t> (j);
                    powA[u] = 2.0 * pA[u];
                    powB[u] = 2.0 * pB[u];
                    powKA[u] = 2.0 * pKA[u];
                    powKB[u] = 2.0 * pKB[u];
                }
                det.update (powA.data(), powB.data(), powKA.data(), powKB.data(), keyState, cfg, curves, dt, 0.0);
                if (frozenCut > 0.0)
                {
                    const double sigma = std::max (0.02, frozenWidth) / 2.3548;
                    for (int j = 0; j < kLlCells; ++j)
                    {
                        const double x = std::log2 (grid.f[static_cast<size_t> (j)] / frozenHz) / sigma;
                        frozen[static_cast<size_t> (j)] = frozenCut * std::exp (-0.5 * x * x);
                    }
                    det.setCuts (frozen.data(), frozen.data());
                }
                const double cap = cfg.maxCutDb > 0.0 ? cfg.maxCutDb : kSafetyCutDb;
                limitCascade (det.cutA(), cutDbA.data(), cap);
                limitCascade (det.cutB(), cutDbB.data(), cap);
                for (int j = 0; j < kLlCells; ++j)
                {
                    const auto u = static_cast<size_t> (j);
                    applyCut (0, u, cutDbA[u], activeA[u]);
                    applyCut (1, u, cutDbB[u], activeB[u]);
                    if ((j & 3) == 0)
                    {
                        for (auto& ch : cutF)
                            ch[u].flush();
                    }
                }
                (void) keyOn;
            }

            /** Scales the per-cell cuts so that the cascade of overlapping peaking filters never exceeds the cap. */
            void limitCascade (const double* in, double* out, double cap) const noexcept
            {
                double worst = 0.0;
                for (int j = 0; j < kLlCells; ++j)
                {
                    double tot = 0.0;
                    for (int i = std::max (0, j - 3); i <= std::min (kLlCells - 1, j + 3); ++i)
                        tot += in[i] * leak[static_cast<size_t> (std::abs (i - j))];
                    worst = std::max (worst, tot);
                }
                const double s = worst > cap ? cap / worst : 1.0;
                for (int j = 0; j < kLlCells; ++j)
                    out[j] = in[j] * s;
            }

            void applyCut (int ch, size_t u, double cutDb, bool& active) noexcept
            {
                auto& f = cutF[static_cast<size_t> (ch)][u];
                if (cutDb < 1.0e-4)
                {
                    if (active)
                        f = Biquad {};
                    active = false;
                    return;
                }
                const double A = std::exp (-cutDb * (kLn10 / 40.0));
                const double c = cosW[u], al = alpha[u];
                const double z1 = f.z1, z2 = f.z2;
                f.set (1.0 + al * A, -2.0 * c, 1.0 - al * A, 1.0 + al / A, -2.0 * c, 1.0 - al / A);
                f.z1 = z1; f.z2 = z2;
                active = true;
            }

            double sr = 48000.0, dt = 0.000333, qCell = 3.6;
            int chunk = 16, counter = 0;
            Grid grid;
            Curves curves;
            bool curvesValid = false;
            Cfg cfg;
            Detector det;
            int keyState = 0;
            std::array<std::array<Biquad, kLlCells>, 4> bp {};
            std::array<std::array<Biquad, kLlCells>, 2> cutF {};
            std::array<double, kLlCells> envA {}, cosW {}, alpha {}, pA {}, pB {}, pKA {}, pKB {};
            std::array<double, kMaxCells> powA {}, powB {}, powKA {}, powKB {}, cutDbA {}, cutDbB {}, frozen {};
            std::array<bool, kLlCells> activeA {}, activeB {};
            std::array<double, 4> leak {};
            double frozenHz = 1000.0, frozenCut = 0.0, frozenWidth = 0.5;
        };
    }

    // ==================================================================================================
    // Public helpers
    int frameSizeFor (double sampleRate) noexcept
    {
        if (! std::isfinite (sampleRate) || sampleRate <= 50000.0)
            return 1024;
        return sampleRate <= 100000.0 ? 2048 : 4096;
    }

    int hopFor (int frameSize, Quality q) noexcept
    {
        const int div = q == Quality::ultra ? 16 : (q == Quality::high ? 8 : 4);
        return std::max (1, frameSize / div);
    }

    int latencyFor (double sampleRate, bool lowLatency) noexcept
    {
        return lowLatency ? 0 : frameSizeFor (sampleRate);
    }

    double pointFrequency (int i, int points) noexcept
    {
        if (points < 2)
            return 20.0;
        return 20.0 * std::pow (1000.0, static_cast<double> (std::clamp (i, 0, points - 1)) / (points - 1));
    }

    double cutDbToGain (double cutDb) noexcept { return dbToLin (-std::max (0.0, cutDb)); }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec>& list = buildSpecs();
        return list;
    }

    // ---- state text -----------------------------------------------------------------------------------------
    std::string encodeState (const UiState& s)
    {
        char buf[160];
        std::snprintf (buf, sizeof buf, "mrSoother1|ql=%d|ll=%d|pr=%d|vm=%d|pd=%d|sb=%d|sq=%d|sp=%d",
                       s.qualityLock ? 1 : 0, s.lowLatencyLock ? 1 : 0, s.plotRangeDb, s.viewMode, s.presetDrawerOpen ? 1 : 0,
                       s.selectedBand, s.savedQuality, s.savedPhase);
        return buf;
    }

    bool decodeState (std::string_view text, UiState& out)
    {
        out = UiState {};
        if (text.empty() || text.size() > 65536)
            return false;
        for (const char ch : text)
            if (static_cast<unsigned char> (ch) < 0x20 || static_cast<unsigned char> (ch) > 0x7E)
                return false;
        size_t pos = text.find ('|');
        if (text.substr (0, pos) != "mrSoother1")
            return false;
        UiState s;
        while (pos != std::string_view::npos)
        {
            const size_t start = pos + 1;
            pos = text.find ('|', start);
            const auto token = text.substr (start, pos == std::string_view::npos ? std::string_view::npos : pos - start);
            const size_t eq = token.find ('=');
            if (eq == std::string_view::npos)
                return false;
            const auto key = token.substr (0, eq);
            const auto val = token.substr (eq + 1);
            if (val.empty() || val.size() > 6)
                return false;
            int v = 0;
            size_t i = 0;
            bool neg = false;
            if (val[0] == '-') { neg = true; i = 1; }
            if (i >= val.size())
                return false;
            for (; i < val.size(); ++i)
            {
                if (val[i] < '0' || val[i] > '9')
                    return false;
                v = v * 10 + (val[i] - '0');
            }
            if (neg) v = -v;
            if (key == "ql") { if (v < 0 || v > 1) return false; s.qualityLock = v != 0; }
            else if (key == "ll") { if (v < 0 || v > 1) return false; s.lowLatencyLock = v != 0; }
            else if (key == "pr") { if (v != 3 && v != 6 && v != 9 && v != 12 && v != 18) return false; s.plotRangeDb = v; }
            else if (key == "vm") { if (v < 0 || v > 1) return false; s.viewMode = v; }
            else if (key == "pd") { if (v < 0 || v > 1) return false; s.presetDrawerOpen = v != 0; }
            else if (key == "sb") { if (v < -1 || v >= bandCount) return false; s.selectedBand = v; }
            else if (key == "sq") { if (v < 0 || v >= qualityCount) return false; s.savedQuality = v; }
            else if (key == "sp") { if (v < 0 || v > 1) return false; s.savedPhase = v; }
            // unknown keys are ignored (forward compatibility)
        }
        out = s;
        return true;
    }

    namespace
    {
        constexpr int kHistory = historyPoints;

        struct TelStore
        {
            std::array<std::atomic<float>, spectrumPoints> in0, in1, cut0, cut1, sens;
            std::array<std::atomic<float>, kHistory> hist;
            std::atomic<int> histHead { 0 };
            std::atomic<float> deepest { 0.0f }, vuL { -120.0f }, vuR { -120.0f }, pkL { -120.0f }, pkR { -120.0f };
            std::atomic<bool> clipL { false }, clipR { false };
            std::atomic<int> keyStatus { 0 }, latency { 0 }, quality { 0 }, phase { 0 }, lowLatency { 0 }, audition { 0 };
            std::atomic<bool> bypassed { false };
            void clear() noexcept
            {
                for (auto* a : { &in0, &in1 }) for (auto& v : *a) v.store (-120.0f, std::memory_order_relaxed);
                for (auto* a : { &cut0, &cut1, &sens }) for (auto& v : *a) v.store (0.0f, std::memory_order_relaxed);
                for (auto& v : hist) v.store (0.0f, std::memory_order_relaxed);
                histHead.store (0);
                deepest.store (0.0f); vuL.store (-120.0f); vuR.store (-120.0f); pkL.store (-120.0f); pkR.store (-120.0f);
                clipL.store (false); clipR.store (false);
            }
        };

        class Impl final : public Effect
        {
        public:
            Impl() : Effect (EffectType::mrSoother)
            {
                tel.clear();
            }

            void prepare (double sampleRate, int) override
            {
                sr = (std::isfinite (sampleRate) && sampleRate > 0.0) ? std::clamp (sampleRate, 8000.0, 384000.0) : 48000.0;
                spectral.prepare (sr);
                tracking.prepare (sr);
                telInterval = std::max (1, static_cast<int> (sr / 30.0));
                smoothCoef = 1.0 - std::exp (-1.0 / (0.008 * sr));
                monCoef = 1.0 - std::exp (-1.0 / (0.010 * sr));
                vuCoef = 1.0 - std::exp (-1.0 / (0.300 * sr));
                keyDecay = std::exp (-1.0 / (0.040 * sr));
                configured = false;
                reset();
            }

            void reset() noexcept override
            {
                spectral.reset();
                tracking.reset();
                configured = false;
                audition.store (static_cast<int> (AuditionMode::normal));
                keyEnv = 0.0;
                keyTick = 0; lastExt = false; lastConn = false;
                keyStatus = KeyStatus::internal;
                telCounter = 0;
                msL = msR = 0.0;
                peakDbHoldL = peakDbHoldR = -120.0;
                peakAccL = peakAccR = 0.0;
                monN = 1.0; monD = monK = monB = 0.0;
                mixS = -1.0;
                fade = 1.0;
                for (auto* b : { &bandL, &bandR })
                    b->clear();
                reduction.store (0.0f, std::memory_order_relaxed);
                tel.clear();
            }

            /** The latency of the configuration the parameters ask for. The host reads it on the message thread before any audio
                runs, so it never waits for the audio thread to commit the switch (that happens at the next block). */
            [[nodiscard]] int latencySamples() const noexcept override
            {
                const bool ll = param (lowLatencyIndex) >= 0.5f;
                return latencyFor (sr > 0.0 ? sr : 48000.0, ll);
            }
            [[nodiscard]] double rate() const noexcept { return sr; }

            void process (float* left, float* right, int numSamples, const float* scL, const float* scR, double) noexcept override
            {
                if (numSamples <= 0 || left == nullptr || right == nullptr)
                    return;
                if (sr <= 0.0)
                    return;
                const bool keyConn = scL != nullptr && scR != nullptr && scL != left && scR != right;
                int done = 0;
                while (done < numSamples)
                {
                    const int m = std::min (128, numSamples - done);
                    processChunk (left + done, right + done, m, keyConn ? scL + done : nullptr, keyConn ? scR + done : nullptr, keyConn);
                    done += m;
                }
            }

            [[nodiscard]] std::string saveState() const override { return encodeState (uiStateNow()); }
            void loadState (std::string_view v) override
            {
                UiState s;
                if (v.empty())
                    setUi (UiState {});
                else if (decodeState (v, s))
                    setUi (s);                  // a text that does not parse completely changes nothing
                audition.store (static_cast<int> (AuditionMode::normal));
            }

            [[nodiscard]] UiState uiStateNow() const
            {
                UiState s;
                s.qualityLock = ui[0].load() != 0; s.lowLatencyLock = ui[1].load() != 0; s.plotRangeDb = ui[2].load();
                s.viewMode = ui[3].load(); s.presetDrawerOpen = ui[4].load() != 0; s.selectedBand = ui[5].load();
                s.savedQuality = ui[6].load(); s.savedPhase = ui[7].load();
                return s;
            }
            void setUi (const UiState& s)
            {
                ui[0].store (s.qualityLock ? 1 : 0); ui[1].store (s.lowLatencyLock ? 1 : 0);
                const int pr = s.plotRangeDb;
                ui[2].store ((pr == 3 || pr == 6 || pr == 9 || pr == 12 || pr == 18) ? pr : 12);
                ui[3].store (std::clamp (s.viewMode, 0, 1)); ui[4].store (s.presetDrawerOpen ? 1 : 0);
                ui[5].store (std::clamp (s.selectedBand, -1, bandCount - 1));
                ui[6].store (std::clamp (s.savedQuality, 0, qualityCount - 1)); ui[7].store (std::clamp (s.savedPhase, 0, 1));
            }

            TelStore tel;
            std::atomic<int> audition { 0 }, listenBandIdx { 0 }, activeLatency { 0 };
            std::atomic<bool> bypass { false };
            std::atomic<double> frozenHz { 1000.0 }, frozenCut { 0.0 }, frozenWidth { 0.5 };
            std::array<std::atomic<int>, 8> ui { { 0, 0, 12, 0, 0, -1, 0, 0 } };

        private:
            [[nodiscard]] std::array<float, paramCount> readSignature() const noexcept
            {
                std::array<float, paramCount> s {};
                for (int i = 0; i < paramCount; ++i)
                    s[static_cast<size_t> (i)] = param (i);
                return s;
            }

            void commitEngine (bool ll, int quality, int phase) noexcept
            {
                activeLL = ll; activeQuality = quality; activePhase = phase;
                if (ll)
                    tracking.reset();
                else
                {
                    spectral.setQuality (quality, phase == 1);
                    spectral.reset();
                }
                activeLatency.store (latencyFor (sr, ll), std::memory_order_relaxed);
                fade = configured ? 0.0 : 1.0;      // a running engine that switches path fades in; the first start does not
                configured = true;
            }

            void processChunk (float* L, float* R, int m, const float* scL, const float* scR, bool keyConn) noexcept
            {
                const Cfg cfg = readCfg (*this);
                const bool wantLL = cfg.lowLatency;
                const int wantQ = wantLL ? 0 : cfg.quality;
                const int wantPh = wantLL ? 0 : cfg.phase;
                const auto sig = readSignature();
                const bool paramsChanged = ! configured || sig != lastSig;
                if (! configured || wantLL != activeLL || wantQ != activeQuality || wantPh != activePhase)
                    commitEngine (wantLL, wantQ, wantPh);
                if (paramsChanged)
                {
                    lastSig = sig;
                    spectral.configure (cfg);
                    tracking.configure (cfg);
                }
                {
                    const double fc = frozenCut.load (std::memory_order_relaxed);
                    const double fh = frozenHz.load (std::memory_order_relaxed), fw = frozenWidth.load (std::memory_order_relaxed);
                    spectral.setFrozen (fh, fc, fw);
                    tracking.setFrozen (fh, fc, fw);
                }
                curCfg = cfg;

                // key state: re-evaluated on a fixed 64-sample grid (so the result never depends on the host block size)
                const bool ext = cfg.external;
                if (ext != lastExt || keyConn != lastConn)
                {
                    lastExt = ext;
                    lastConn = keyConn;
                    keyTick = 0;
                }
                const bool keyOn = ext && keyConn;

                // monitoring targets
                const bool byp = bypass.load (std::memory_order_relaxed);
                auto aud = static_cast<AuditionMode> (std::clamp (audition.load (std::memory_order_relaxed), 0, 3));
                if (byp || (aud == AuditionMode::keyListen && ! keyOn))
                    aud = AuditionMode::normal;
                const double tN = aud == AuditionMode::normal ? 1.0 : 0.0, tD = aud == AuditionMode::delta ? 1.0 : 0.0,
                             tK = aud == AuditionMode::keyListen ? 1.0 : 0.0, tB = aud == AuditionMode::bandListen ? 1.0 : 0.0;
                const double mixT = byp ? 0.0 : cfg.mix, outT = byp ? 1.0 : dbToLin (cfg.outDb), trimT = dbToLin (cfg.wetTrimDb);
                activeAudition = aud;
                if (mixS < 0.0) { mixS = mixT; outS = outT; trimS = trimT; monN = tN; monD = tD; monK = tK; monB = tB; }
                if (aud == AuditionMode::bandListen)
                    designListen (cfg);

                for (int i = 0; i < m; ++i)
                {
                    const float xl = sanitizeIn (L[i]), xr = sanitizeIn (R[i]);
                    float kl = 0.0f, kr = 0.0f;
                    if (keyOn)
                    {
                        kl = sanitizeIn (scL[i]);
                        kr = sanitizeIn (scR[i]);
                    }
                    if (ext && keyConn)
                        keyEnv = std::max (static_cast<double> (std::max (std::fabs (kl), std::fabs (kr))), keyEnv * keyDecay);
                    if ((keyTick++ & 63) == 0)
                        updateKeyState (ext, keyConn);
                    const Aligned al = activeLL ? tracking.processSample (xl, xr, kl, kr, keyOn) : spectral.processSample (xl, xr, kl, kr, keyOn);

                    mixS += smoothCoef * (mixT - mixS); outS += smoothCoef * (outT - outS); trimS += smoothCoef * (trimT - trimS);
                    monN += monCoef * (tN - monN); monD += monCoef * (tD - monD); monK += monCoef * (tK - monK); monB += monCoef * (tB - monB);
                    if (fade < 1.0) { fade = std::min (1.0, fade + 1.0 / (0.010 * sr)); }

                    const double dl = al.dryL, dr = al.dryR, wl = al.wetL, wr = al.wetR;
                    double outL = (dl + mixS * (wl * trimS - dl)) * outS;
                    double outR = (dr + mixS * (wr * trimS - dr)) * outS;
                    const bool monitoring = monN < 0.9999;
                    if (monitoring)
                    {
                        double bl = 0.0, br = 0.0;
                        if (monB > 1.0e-6)
                        {
                            bl = bandL.tick (dl);
                            br = bandR.tick (dr);
                        }
                        outL = monN * outL + monD * (dl - wl) + monK * al.keyL + monB * bl;
                        outR = monN * outR + monD * (dr - wr) + monK * al.keyR + monB * br;
                        outL = clampd (outL, -2.0, 2.0);
                        outR = clampd (outR, -2.0, 2.0);
                    }
                    outL *= fade;
                    outR *= fade;
                    const float fl = std::isfinite (outL) ? static_cast<float> (outL) : 0.0f;
                    const float fr = std::isfinite (outR) ? static_cast<float> (outR) : 0.0f;
                    L[i] = fl;
                    R[i] = fr;

                    msL += vuCoef * (static_cast<double> (fl) * fl - msL);
                    msR += vuCoef * (static_cast<double> (fr) * fr - msR);
                    peakAccL = std::max (peakAccL, static_cast<double> (std::fabs (fl)));
                    peakAccR = std::max (peakAccR, static_cast<double> (std::fabs (fr)));
                    if (++telCounter >= telInterval)
                    {
                        telCounter = 0;
                        publish();
                    }
                }
                snapSmoothers (tN, tD, tK, tB, mixT, outT, trimT);
            }

            void updateKeyState (bool ext, bool conn) noexcept
            {
                KeyStatus ks = KeyStatus::internal;
                int detKey = 0;
                if (ext)
                {
                    if (! conn)
                    {
                        ks = KeyStatus::missing;
                        detKey = 2;
                    }
                    else if (keyEnv < 3.0e-5)
                    {
                        ks = KeyStatus::connectedSilent;
                        detKey = 2;
                    }
                    else
                    {
                        ks = KeyStatus::connectedActive;
                        detKey = 1;
                    }
                }
                keyStatus = ks;
                spectral.setKeyState (detKey);
                tracking.setKeyState (detKey);
            }

            void snapSmoothers (double tN, double tD, double tK, double tB, double mixT, double outT, double trimT) noexcept
            {
                auto snap = [] (double& v, double t) { if (std::fabs (v - t) < 1.0e-7) v = t; };
                snap (monN, tN); snap (monD, tD); snap (monK, tK); snap (monB, tB);
                snap (mixS, mixT); snap (outS, outT); snap (trimS, trimT);
            }

            void designListen (const Cfg& cfg) noexcept
            {
                const int b = std::clamp (listenBandIdx.load (std::memory_order_relaxed), 0, bandCount - 1);
                const auto& bc = cfg.bands[static_cast<size_t> (b)];
                const double f = bc.freq;
                switch (static_cast<Shape> (bc.shape))
                {
                    case Shape::bell: case Shape::bandPass:   designBandpass (bandL, f, std::max (0.5, bc.q), sr); break;
                    case Shape::bandReject:                   designNotch (bandL, f, std::max (0.5, bc.q), sr); break;
                    case Shape::lowShelf: case Shape::highCut: designLowpass (bandL, f, 0.7071, sr); break;
                    case Shape::highShelf: case Shape::lowCut: designHighpass (bandL, f, 0.7071, sr); break;
                    case Shape::tilt:
                        if (bc.sens >= 0.0) designHighpass (bandL, f, 0.7071, sr); else designLowpass (bandL, f, 0.7071, sr);
                        break;
                }
                const double z1 = bandR.z1, z2 = bandR.z2;
                const double l1 = bandL.z1, l2 = bandL.z2;
                bandR = bandL;
                bandR.z1 = z1; bandR.z2 = z2;
                bandL.z1 = l1; bandL.z2 = l2;
            }

            void publish() noexcept
            {
                const Display d = activeLL ? tracking.display() : spectral.display();
                const bool byp = bypass.load (std::memory_order_relaxed);
                const double mix = byp ? 0.0 : curCfg.mix;
                double deepest = 0.0;
                for (int i = 0; i < spectrumPoints; ++i)
                {
                    const double pf = pointFrequency (i);
                    const auto u = static_cast<size_t> (i);
                    tel.in0[u].store (static_cast<float> (clampd (d.grid->sample (d.levelA, pf), -120.0, 12.0)), std::memory_order_relaxed);
                    tel.in1[u].store (static_cast<float> (clampd (d.grid->sample (d.levelB, pf), -120.0, 12.0)), std::memory_order_relaxed);
                    const double c0 = effectiveCut (d.grid->sample (d.cutA, pf), mix), c1 = effectiveCut (d.grid->sample (d.cutB, pf), mix);
                    tel.cut0[u].store (static_cast<float> (c0), std::memory_order_relaxed);
                    tel.cut1[u].store (static_cast<float> (c1), std::memory_order_relaxed);
                    tel.sens[u].store (static_cast<float> (d.grid->sample (d.sens, pf)), std::memory_order_relaxed);
                    deepest = std::max ({ deepest, c0, c1 });
                }
                tel.deepest.store (static_cast<float> (deepest), std::memory_order_relaxed);
                reduction.store (static_cast<float> (-deepest), std::memory_order_relaxed);
                const int head = tel.histHead.load (std::memory_order_relaxed);
                tel.hist[static_cast<size_t> (head)].store (static_cast<float> (deepest), std::memory_order_relaxed);
                tel.histHead.store ((head + 1) % kHistory, std::memory_order_relaxed);

                auto toDbfs = [] (double v) { return std::max (-120.0, 20.0 * std::log10 (v + 1.0e-9)); };
                tel.vuL.store (static_cast<float> (std::max (-120.0, 10.0 * std::log10 (msL + 1.0e-12))), std::memory_order_relaxed);
                tel.vuR.store (static_cast<float> (std::max (-120.0, 10.0 * std::log10 (msR + 1.0e-12))), std::memory_order_relaxed);
                peakDbHoldL = std::max (toDbfs (peakAccL), peakDbHoldL - 0.7);
                peakDbHoldR = std::max (toDbfs (peakAccR), peakDbHoldR - 0.7);
                tel.pkL.store (static_cast<float> (peakDbHoldL), std::memory_order_relaxed);
                tel.pkR.store (static_cast<float> (peakDbHoldR), std::memory_order_relaxed);
                if (peakAccL >= 1.0) tel.clipL.store (true, std::memory_order_relaxed);
                if (peakAccR >= 1.0) tel.clipR.store (true, std::memory_order_relaxed);
                peakAccL = peakAccR = 0.0;
                tel.keyStatus.store (static_cast<int> (keyStatus), std::memory_order_relaxed);
                tel.latency.store (activeLatency.load (std::memory_order_relaxed), std::memory_order_relaxed);
                tel.quality.store (activeQuality, std::memory_order_relaxed);
                tel.phase.store (activePhase, std::memory_order_relaxed);
                tel.lowLatency.store (activeLL ? 1 : 0, std::memory_order_relaxed);
                tel.audition.store (static_cast<int> (activeAudition), std::memory_order_relaxed);
                tel.bypassed.store (byp, std::memory_order_relaxed);
            }

            [[nodiscard]] static double effectiveCut (double cutDb, double mix) noexcept
            {
                if (cutDb <= 0.0 || mix <= 0.0)
                    return 0.0;
                const double g = 1.0 - mix * (1.0 - dbToLin (-cutDb));
                return std::max (0.0, -20.0 * std::log10 (std::max (g, 1.0e-6)));
            }

            double sr = 0.0;
            SpectralEngine spectral;
            TrackingEngine tracking;
            Cfg curCfg;
            std::array<float, paramCount> lastSig {};
            bool configured = false, activeLL = false;
            int activeQuality = 0, activePhase = 0;
            AuditionMode activeAudition = AuditionMode::normal;
            KeyStatus keyStatus = KeyStatus::internal;
            bool lastExt = false, lastConn = false;
            int keyTick = 0;
            double keyEnv = 0.0, keyDecay = 0.99, smoothCoef = 0.01, monCoef = 0.01, vuCoef = 0.0001;
            double mixS = -1.0, outS = 1.0, trimS = 1.0, monN = 1.0, monD = 0.0, monK = 0.0, monB = 0.0, fade = 1.0;
            double msL = 0.0, msR = 0.0, peakAccL = 0.0, peakAccR = 0.0, peakDbHoldL = -120.0, peakDbHoldR = -120.0;
            int telCounter = 0, telInterval = 1600;
            Biquad bandL, bandR;
        };

        [[nodiscard]] Impl* asImpl (Effect& fx) noexcept
        {
            return fx.type() == EffectType::mrSoother ? static_cast<Impl*> (&fx) : nullptr;
        }
        [[nodiscard]] const Impl* asImpl (const Effect& fx) noexcept
        {
            return fx.type() == EffectType::mrSoother ? static_cast<const Impl*> (&fx) : nullptr;
        }
    }

    std::unique_ptr<Effect> create() { return std::make_unique<Impl>(); }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        Telemetry t;
        const auto* p = asImpl (fx);
        if (p == nullptr)
            return t;
        const auto& s = p->tel;
        for (size_t i = 0; i < static_cast<size_t> (spectrumPoints); ++i)
        {
            t.inputSpectrumDb0[i] = s.in0[i].load (std::memory_order_relaxed);
            t.inputSpectrumDb1[i] = s.in1[i].load (std::memory_order_relaxed);
            t.cutDb0[i] = s.cut0[i].load (std::memory_order_relaxed);
            t.cutDb1[i] = s.cut1[i].load (std::memory_order_relaxed);
            t.sensitivityDb[i] = s.sens[i].load (std::memory_order_relaxed);
        }
        const int head = s.histHead.load (std::memory_order_relaxed);
        for (int i = 0; i < kHistory; ++i)
            t.reductionHistoryDb[static_cast<size_t> (i)] = s.hist[static_cast<size_t> ((head + i) % kHistory)].load (std::memory_order_relaxed);
        t.deepestCutDb = s.deepest.load (std::memory_order_relaxed);
        t.vuDbL = s.vuL.load (std::memory_order_relaxed); t.vuDbR = s.vuR.load (std::memory_order_relaxed);
        t.peakDbL = s.pkL.load (std::memory_order_relaxed); t.peakDbR = s.pkR.load (std::memory_order_relaxed);
        t.clipL = s.clipL.load (std::memory_order_relaxed); t.clipR = s.clipR.load (std::memory_order_relaxed);
        t.keyStatus = static_cast<KeyStatus> (std::clamp (s.keyStatus.load (std::memory_order_relaxed), 0, 3));
        t.latencySamples = p->latencySamples();
        const double rate = p->rate();
        t.latencyMs = rate > 0.0 ? static_cast<float> (1000.0 * t.latencySamples / rate) : 0.0f;
        t.activeQuality = static_cast<Quality> (std::clamp (s.quality.load (std::memory_order_relaxed), 0, 2));
        t.activePhase = static_cast<Phase> (std::clamp (s.phase.load (std::memory_order_relaxed), 0, 1));
        t.activeLowLatency = s.lowLatency.load (std::memory_order_relaxed) != 0;
        t.activeAudition = static_cast<AuditionMode> (std::clamp (s.audition.load (std::memory_order_relaxed), 0, 3));
        t.bypassed = s.bypassed.load (std::memory_order_relaxed);
        return t;
    }

    void setAuditionMode (Effect& fx, AuditionMode m) noexcept
    {
        if (auto* p = asImpl (fx))
            p->audition.store (static_cast<int> (m), std::memory_order_relaxed);
    }
    AuditionMode auditionMode (const Effect& fx) noexcept
    {
        const auto* p = asImpl (fx);
        return p != nullptr ? static_cast<AuditionMode> (std::clamp (p->audition.load (std::memory_order_relaxed), 0, 3)) : AuditionMode::normal;
    }
    void setListenBand (Effect& fx, int band) noexcept
    {
        if (auto* p = asImpl (fx))
            p->listenBandIdx.store (std::clamp (band, 0, bandCount - 1), std::memory_order_relaxed);
    }
    int listenBand (const Effect& fx) noexcept
    {
        const auto* p = asImpl (fx);
        return p != nullptr ? p->listenBandIdx.load (std::memory_order_relaxed) : 0;
    }
    void setBypass (Effect& fx, bool on) noexcept
    {
        if (auto* p = asImpl (fx))
        {
            p->bypass.store (on, std::memory_order_relaxed);
            p->audition.store (static_cast<int> (AuditionMode::normal), std::memory_order_relaxed);
        }
    }
    bool isBypassed (const Effect& fx) noexcept
    {
        const auto* p = asImpl (fx);
        return p != nullptr && p->bypass.load (std::memory_order_relaxed);
    }
    void resetClip (Effect& fx) noexcept
    {
        if (auto* p = asImpl (fx))
        {
            p->tel.clipL.store (false); p->tel.clipR.store (false);
            p->tel.pkL.store (-120.0f); p->tel.pkR.store (-120.0f);
        }
    }
    void setFrozenCut (Effect& fx, double freqHz, double cutDb, double widthOctaves) noexcept
    {
        if (auto* p = asImpl (fx))
        {
            p->frozenHz.store (clampd (finiteOr (freqHz, 1000.0), 20.0, 20000.0));
            p->frozenWidth.store (clampd (finiteOr (widthOctaves, 0.5), 0.02, 6.0));
            p->frozenCut.store (cutDb > 0.0 ? std::min (finiteOr (cutDb, 0.0), 30.0) : 0.0);
        }
    }

    UiState uiState (const Effect& fx)
    {
        const auto* p = asImpl (fx);
        return p != nullptr ? p->uiStateNow() : UiState {};
    }
    void setUiState (Effect& fx, const UiState& s)
    {
        if (auto* p = asImpl (fx))
            p->setUi (s);
    }

    double sensitivityDbAt (const Effect& fx, double freqHz, int channel)
    {
        return sensTotal (readCfg (fx), freqHz, channel == 0 ? 0 : 1);
    }
    double bandSensitivityDbAt (const Effect& fx, int band, double freqHz)
    {
        if (band < 0 || band >= bandCount)
            return 0.0;
        return bandSens (readCfg (fx).bands[static_cast<size_t> (band)], freqHz, 0);
    }
    double windowWeightAt (const Effect& fx, double freqHz, double sampleRate)
    {
        return windowWeight (readCfg (fx), freqHz, sampleRate);
    }
    double detailAt (const Effect& fx, double freqHz) { return detailPctAt (readCfg (fx), freqHz); }
    double attackMsAt (const Effect& fx, double freqHz) { return attackMsEff (readCfg (fx), freqHz); }
    double releaseMsAt (const Effect& fx, double freqHz) { return releaseMsEff (readCfg (fx), freqHz); }
}
