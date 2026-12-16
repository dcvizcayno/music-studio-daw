#include <ms/dsp/MrFabPi.h>

#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

namespace ms::dsp::mrFabPi
{
    namespace
    {
        constexpr double kPi    = std::numbers::pi;
        constexpr double kTwoPi = 2.0 * std::numbers::pi;
        constexpr int kMaxChannels = 16;
        constexpr int kMaxSec      = 16;     // sections per cascade (tilt shelves at 96 dB/oct use two sets of eight)
        constexpr int kChunk       = 32;     // base-rate samples per coefficient update
        constexpr int kOs          = detail::Oversampler4::factor;
        constexpr int kBlock       = 1024;   // linear phase block, FFT size 2 * kBlock
        constexpr int kFftN        = 2 * kBlock;
        constexpr int kBins        = kBlock + 1;
        constexpr int kSpecN       = 2048;   // spectral dynamics FFT
        constexpr int kSpecHop     = 512;
        constexpr int kSpecBins    = kSpecN / 2 + 1;
        constexpr int kMaxPartitions = 128;  // 131072 taps / 1024
        constexpr double kMinFreq = 10.0, kMaxFreq = 30000.0;
        [[nodiscard]] constexpr int tapsFor (int resolution) noexcept { return resolution >= 4 ? 131072 : 4096 << std::max (0, resolution); }

        [[nodiscard]] inline float sanitize (float x) noexcept
        {
            if (! std::isfinite (x))
                return 0.0f;
            if (std::fabs (x) < 1.0e-20f)
                return 0.0f;
            return std::clamp (x, -64.0f, 64.0f);
        }
        [[nodiscard]] inline double dbToGain (double db) noexcept { return std::pow (10.0, db * 0.05); }
        [[nodiscard]] inline float finiteOr (float v, float fallback) noexcept { return std::isfinite (v) ? v : fallback; }

        // ------------------------------------------------------------------------------------
        // Parameter table
        [[nodiscard]] std::string twoDigits (int n)
        {
            char buf[8];
            std::snprintf (buf, sizeof buf, "%02d", n);
            return buf;
        }

        const std::vector<ParamSpec>& buildSpecs()
        {
            // Strings must outlive the specs: keep them in a static vector reserved up front (no reallocation).
            static std::vector<std::string> strings;
            static std::vector<ParamSpec> list;
            strings.reserve (static_cast<size_t> (bandCount) * paramsPerBand * 2 + 64);
            auto keep = [&] (const std::string& s) -> const char*
            {
                strings.push_back (s);
                return strings.back().c_str();
            };
            // ParamSpec { id, name, unit, min, max, default, logarithmic, toggle, choices }
            list = {
                ParamSpec { "processingMode",   "Processing Mode",  "",   0.0f, 2.0f, 1.0f, false, false, "Zero Latency|Natural Phase|Linear Phase" },
                ParamSpec { "linearResolution", "Linear Resolution", "",  0.0f, 4.0f, 1.0f, false, false, "Low|Medium|High|Very High|Maximum" },
                ParamSpec { "characterMode",    "Character",        "",   0.0f, 2.0f, 0.0f, false, false, "Clean|Subtle|Warm" },
                ParamSpec { "outputGainDb",     "Output Gain",      "dB", -96.0f, 36.0f, 0.0f, false, false, nullptr },
                ParamSpec { "outputPan",        "Output Pan",       "",   -1.0f, 1.0f, 0.0f, false, false, nullptr },
                ParamSpec { "outputPanMode",    "Pan Mode",         "",   0.0f, 1.0f, 0.0f, false, false, "L/R|M/S" },
                ParamSpec { "gainScale",        "Gain Scale",       "%",  0.0f, 2.0f, 1.0f, false, false, nullptr },
                ParamSpec { "autoGain",         "Auto Gain",        "",   0.0f, 1.0f, 0.0f, false, true,  nullptr },
                ParamSpec { "phaseInvert",      "Phase Invert",     "",   0.0f, 1.0f, 0.0f, false, true,  nullptr },
                ParamSpec { "active",           "Active",           "",   0.0f, 1.0f, 1.0f, false, true,  "Bypass|Active" },
                ParamSpec { "displayRange",     "Display Range",    "",   0.0f, 3.0f, 2.0f, false, false, "+/-3 dB|+/-6 dB|+/-12 dB|+/-30 dB" },
                ParamSpec { "gainQInteraction", "Gain-Q Interaction", "", 0.0f, 1.0f, 0.0f, false, true,  nullptr },
                ParamSpec { "soloBand",         "Solo Band",        "",   -1.0f, 23.0f, -1.0f, false, false, nullptr },
                ParamSpec { "soloLevelDb",      "Solo Level",       "dB", -24.0f, 12.0f, 0.0f, false, false, nullptr },
                ParamSpec { "analyzerPre",      "Analyzer Pre",     "",   0.0f, 1.0f, 1.0f, false, true,  nullptr },
                ParamSpec { "analyzerPost",     "Analyzer Post",    "",   0.0f, 1.0f, 1.0f, false, true,  nullptr },
                ParamSpec { "analyzerSc",       "Analyzer SC",      "",   0.0f, 1.0f, 0.0f, false, true,  nullptr },
                ParamSpec { "analyzerRes",      "Analyzer Resolution", "", 0.0f, 3.0f, 2.0f, false, false, "1024|2048|4096|8192" },
                ParamSpec { "analyzerTilt",     "Analyzer Tilt",    "dB", 0.0f, 9.0f, 4.5f, false, false, nullptr },
                ParamSpec { "analyzerFreeze",   "Analyzer Freeze",  "",   0.0f, 1.0f, 0.0f, false, true,  nullptr },
                ParamSpec { "pianoVisible",     "Piano Display",    "",   0.0f, 1.0f, 0.0f, false, true,  nullptr },
                ParamSpec { "channelLayout",    "Channel Layout",   "",   0.0f, 4.0f, 0.0f, false, false, "Stereo|Mono|5.1|7.1.4|9.1.6" } };

            for (int b = 0; b < bandCount; ++b)
            {
                const std::string n = twoDigits (b + 1);
                const std::string pre = "b" + n + "_";
                const std::string lab = "Band " + std::to_string (b + 1) + " ";
                auto add = [&] (const char* idSuffix, const char* nameSuffix, const char* unit, float lo, float hi, float def,
                                bool logarithmic, bool toggle, const char* choices)
                {
                    list.push_back (ParamSpec { keep (pre + idSuffix), keep (lab + nameSuffix), unit, lo, hi, def, logarithmic, toggle, choices });
                };
                add ("enabled",     "Enabled",     "",   0.0f, 2.0f, 0.0f, false, false, "Off|Active|Bypassed");
                add ("shape",       "Shape",       "",   0.0f, 9.0f, 0.0f, false, false, "Bell|Low Shelf|Low Cut|High Shelf|High Cut|Notch|Band Pass|Tilt Shelf|Flat Tilt|All Pass");
                add ("freq",        "Frequency",   "Hz", 10.0f, 30000.0f, 1000.0f, true, false, nullptr);
                add ("gain",        "Gain",        "dB", -30.0f, 30.0f, 0.0f, false, false, nullptr);
                add ("q",           "Q",           "",   0.025f, 40.0f, 1.0f, true, false, nullptr);
                add ("slope",       "Slope",       "dB/oct", 0.0f, 97.0f, 12.0f, false, false, nullptr);
                add ("place",       "Placement",   "",   0.0f, 11.0f, 0.0f, false, false, "Stereo|Left|Right|Mid|Side|All|Center|L/R|Lss/Rss|Lsr/Rsr|LFE|Heights");
                add ("dynRange",    "Dynamic Range", "dB", -30.0f, 30.0f, 0.0f, false, false, nullptr);
                add ("dynThresh",   "Dynamic Threshold", "dB", -60.0f, 1.0f, 1.0f, false, false, nullptr);
                add ("dynAttack",   "Dynamic Attack", "", 0.0f, 1.0f, 0.5f, false, false, nullptr);
                add ("dynRelease",  "Dynamic Release", "", 0.0f, 1.0f, 0.5f, false, false, nullptr);
                add ("dynTrigger",  "Dynamic Trigger", "", 0.0f, 1.0f, 0.0f, false, false, "Band|Free");
                add ("dynScLow",    "Detector Low", "Hz", 20.0f, 20000.0f, 20.0f, true, false, nullptr);
                add ("dynScHigh",   "Detector High", "Hz", 20.0f, 20000.0f, 20000.0f, true, false, nullptr);
                add ("dynExtSc",    "External Side-chain", "", 0.0f, 1.0f, 0.0f, false, true, nullptr);
                add ("spectral",    "Spectral", "",   0.0f, 1.0f, 0.0f, false, true, nullptr);
                add ("specDensity", "Spectral Density", "", 0.0f, 1.0f, 0.5f, false, false, nullptr);
                add ("specTilt",    "Spectral Tilt", "", 0.0f, 1.0f, 1.0f, false, true, nullptr);
            }
            return list;
        }

        // ------------------------------------------------------------------------------------
        struct BandParams
        {
            int   enabled = 0;
            Shape shape = Shape::bell;
            float freq = 1000.0f, gain = 0.0f, q = 1.0f, slope = 12.0f;
            int   place = 0;
            float dynRange = 0.0f, dynThresh = 1.0f, dynAttack = 0.5f, dynRelease = 0.5f;
            int   trigger = 0;
            float scLow = 20.0f, scHigh = 20000.0f;
            bool  extSc = false, spectral = false;
            float density = 0.5f;
            bool  specTilt = true;

            [[nodiscard]] bool isOn() const noexcept { return enabled == 1; }
            bool operator== (const BandParams&) const = default;
        };

        struct GlobalParams
        {
            int mode = 1, resolution = 1, character = 0;
            float outDb = 0.0f, pan = 0.0f;
            int panMode = 0;
            float gainScale = 1.0f;
            bool autoGain = false, invert = false, active = true, gainQ = false;
            int solo = -1;
            float soloDb = 0.0f;
            bool anaPre = true, anaPost = true, anaSc = false;
            int anaRes = 2;
            float anaTilt = 4.5f;
            bool freeze = false;
            int layout = 0;
        };

        [[nodiscard]] inline int ichoice (const Effect& fx, int idx, int lo, int hi, int def) noexcept
        {
            const float v = fx.param (idx);
            return std::clamp (std::isfinite (v) ? static_cast<int> (std::lround (v)) : def, lo, hi);
        }
        [[nodiscard]] inline float fclamp (const Effect& fx, int idx, float lo, float hi, float def) noexcept
        {
            return std::clamp (finiteOr (fx.param (idx), def), lo, hi);
        }

        [[nodiscard]] BandParams readBand (const Effect& fx, int b) noexcept
        {
            const int base = bandBase (b);
            BandParams p;
            p.enabled   = ichoice (fx, base + bEnabled, 0, 2, 0);
            p.shape     = static_cast<Shape> (ichoice (fx, base + bShape, 0, shapeCount - 1, 0));
            p.freq      = fclamp (fx, base + bFreq, 10.0f, 30000.0f, 1000.0f);
            p.gain      = fclamp (fx, base + bGain, -30.0f, 30.0f, 0.0f);
            p.q         = fclamp (fx, base + bQ, 0.025f, 40.0f, 1.0f);
            p.slope     = fclamp (fx, base + bSlope, 0.0f, 97.0f, 12.0f);
            p.place     = ichoice (fx, base + bPlace, 0, placeCount - 1, 0);
            p.dynRange  = fclamp (fx, base + bDynRange, -30.0f, 30.0f, 0.0f);
            p.dynThresh = fclamp (fx, base + bDynThresh, -60.0f, 1.0f, 1.0f);
            p.dynAttack = fclamp (fx, base + bDynAttack, 0.0f, 1.0f, 0.5f);
            p.dynRelease = fclamp (fx, base + bDynRelease, 0.0f, 1.0f, 0.5f);
            p.trigger   = ichoice (fx, base + bDynTrigger, 0, 1, 0);
            p.scLow     = fclamp (fx, base + bDynScLow, 20.0f, 20000.0f, 20.0f);
            p.scHigh    = fclamp (fx, base + bDynScHigh, 20.0f, 20000.0f, 20000.0f);
            p.extSc     = fx.param (base + bDynExtSc) >= 0.5f;
            p.spectral  = fx.param (base + bSpectral) >= 0.5f;
            p.density   = fclamp (fx, base + bSpecDensity, 0.0f, 1.0f, 0.5f);
            p.specTilt  = fx.param (base + bSpecTilt) >= 0.5f;
            return p;
        }

        [[nodiscard]] GlobalParams readGlobal (const Effect& fx) noexcept
        {
            GlobalParams g;
            g.mode       = ichoice (fx, processingModeIndex, 0, 2, 1);
            g.resolution = ichoice (fx, linearResolutionIndex, 0, 4, 1);
            g.character  = ichoice (fx, characterModeIndex, 0, 2, 0);
            g.outDb      = fclamp (fx, outputGainDbIndex, minOutputDb, maxOutputDb, 0.0f);
            g.pan        = fclamp (fx, outputPanIndex, -1.0f, 1.0f, 0.0f);
            g.panMode    = ichoice (fx, outputPanModeIndex, 0, 1, 0);
            g.gainScale  = fclamp (fx, gainScaleIndex, 0.0f, 2.0f, 1.0f);
            g.autoGain   = fx.param (autoGainIndex) >= 0.5f;
            g.invert     = fx.param (phaseInvertIndex) >= 0.5f;
            g.active     = fx.param (activeIndex) >= 0.5f;
            g.gainQ      = fx.param (gainQInteractionIndex) >= 0.5f;
            g.solo       = std::clamp (std::isfinite (fx.param (soloBandIndex)) ? static_cast<int> (std::lround (fx.param (soloBandIndex))) : -1, -1, bandCount - 1);
            g.soloDb     = fclamp (fx, soloLevelDbIndex, -24.0f, 12.0f, 0.0f);
            g.anaPre     = fx.param (analyzerPreIndex) >= 0.5f;
            g.anaPost    = fx.param (analyzerPostIndex) >= 0.5f;
            g.anaSc      = fx.param (analyzerScIndex) >= 0.5f;
            g.anaRes     = ichoice (fx, analyzerResIndex, 0, 3, 2);
            g.anaTilt    = fclamp (fx, analyzerTiltIndex, 0.0f, 9.0f, 4.5f);
            g.freeze     = fx.param (analyzerFreezeIndex) >= 0.5f;
            g.layout     = ichoice (fx, channelLayoutIndex, 0, 4, 0);
            return g;
        }

        [[nodiscard]] constexpr bool usesGain (Shape s) noexcept
        {
            return s == Shape::bell || s == Shape::lowShelf || s == Shape::highShelf || s == Shape::tiltShelf || s == Shape::flatTilt;
        }
        [[nodiscard]] constexpr bool dynamicCapable (Shape s) noexcept { return usesGain (s); }
        [[nodiscard]] constexpr bool spectralCapable (Shape s) noexcept
        {
            return s == Shape::bell || s == Shape::lowShelf || s == Shape::highShelf;
        }

        /** The band's static gain in dB after the Gain Scale (cuts, notch, band pass and all pass ignore both). */
        [[nodiscard]] inline double staticGainDb (const BandParams& b, double gainScale) noexcept
        {
            return usesGain (b.shape) ? std::clamp (static_cast<double> (b.gain) * gainScale, -30.0, 30.0) : 0.0;
        }

        // ------------------------------------------------------------------------------------
        // Filter design. Every section is an analog prototype normalised to its corner or centre at
        // s = 1, mapped with s = beta * (1 - z^-1) / (1 + z^-1) where beta = tan (pi f / sr), so the
        // digital response equals the analog one at the band frequency.
        struct Biq
        {
            double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        };

        struct Cascade
        {
            int n = 0;
            std::array<Biq, kMaxSec> s {};
            void add (const Biq& q) noexcept { if (n < kMaxSec) s[static_cast<size_t> (n++)] = q; }
        };

        struct BandFilter
        {
            int key = 0;           ///< integer variant of cascade `a` (state hand-over when it moves by one)
            float t = 0.0f;        ///< weight of cascade `b` (0 = only `a`)
            Cascade a, b;
        };

        [[nodiscard]] Biq second (double n2, double n1, double n0, double d2, double d1, double d0, double beta) noexcept
        {
            const double ib = 1.0 / beta;   // s = u / beta, u = (1 - z^-1) / (1 + z^-1)
            const double nb = n2 * ib * ib, ns = n1 * ib;
            const double db = d2 * ib * ib, ds = d1 * ib;
            const double N0 = nb + ns + n0, N1 = 2.0 * (n0 - nb), N2 = nb - ns + n0;
            const double D0 = db + ds + d0, D1 = 2.0 * (d0 - db), D2 = db - ds + d0;
            Biq q;
            if (! (std::abs (D0) > 1.0e-30))
                return q;
            q.b0 = N0 / D0; q.b1 = N1 / D0; q.b2 = N2 / D0; q.a1 = D1 / D0; q.a2 = D2 / D0;
            return q;
        }
        [[nodiscard]] Biq first (double n1, double n0, double d1, double d0, double beta) noexcept
        {
            const double ib = 1.0 / beta;
            const double N0 = n1 * ib + n0, N1 = n0 - n1 * ib;
            const double D0 = d1 * ib + d0, D1 = d0 - d1 * ib;
            Biq q;
            if (! (std::abs (D0) > 1.0e-30))
                return q;
            q.b0 = N0 / D0; q.b1 = N1 / D0; q.a1 = D1 / D0;
            return q;
        }

        [[nodiscard]] inline double betaFor (double f, double sr) noexcept
        {
            const double fc = std::clamp (f, 1.0, 0.4975 * sr);
            return std::tan (kPi * fc / sr);
        }

        [[nodiscard]] double protoDb (Shape s, double x, double A, double q) noexcept
        {
            const double a = 1.0 - x * x;
            if (s == Shape::bell)
                return 10.0 * std::log10 ((a * a + (x * A / q) * (x * A / q)) / (a * a + (x / (A * q)) * (x / (A * q))));
            const double d = a * a + (x / q) * (x / q);
            if (s == Shape::notch)
                return 10.0 * std::log10 (a * a / d + 1.0e-12);
            return 10.0 * std::log10 ((x / q) * (x / q) / d + 1.0e-12);
        }

        [[nodiscard]] inline std::complex<double> biqResponse (const Biq& q, double cosw, double sinw, double cos2w, double sin2w) noexcept
        {
            using C = std::complex<double>;
            const C num (q.b0 + q.b1 * cosw + q.b2 * cos2w, -(q.b1 * sinw + q.b2 * sin2w));
            const C den (1.0 + q.a1 * cosw + q.a2 * cos2w, -(q.a1 * sinw + q.a2 * sin2w));
            return num / den;
        }

        /** Q for the zero latency design that keeps a bell/notch/band-pass close to its analog curve when the band
            sits high (the bilinear map squeezes everything towards Nyquist): a least-squares fit, in dB, of the digital
            curve to the analog prototype over two octaves either side, with the centre gain left exact. */
        [[nodiscard]] double compensatedQ (Shape shape, double f0, double q, double gainDb, double sr) noexcept
        {
            if (f0 < 0.1 * sr)
                return q;
            const double A = std::pow (10.0, gainDb / 40.0);
            constexpr int points = 33;
            std::array<double, points> freqs, target;
            const double fTop = std::min (0.97 * 0.5 * sr, f0 * 4.0), fBot = f0 * 0.25;
            for (int i = 0; i < points; ++i)
            {
                freqs[static_cast<size_t> (i)] = fBot * std::pow (fTop / fBot, i / static_cast<double> (points - 1));
                target[static_cast<size_t> (i)] = std::max (-60.0, protoDb (shape, freqs[static_cast<size_t> (i)] / f0, A, q));
            }
            const double beta = betaFor (f0, sr);
            auto cost = [&] (double qq)
            {
                Biq bq;
                if (shape == Shape::bell)         bq = second (1, A / qq, 1, 1, 1.0 / (A * qq), 1, beta);
                else if (shape == Shape::notch)   bq = second (1, 0, 1, 1, 1.0 / qq, 1, beta);
                else                              bq = second (0, 1.0 / qq, 0, 1, 1.0 / qq, 1, beta);
                double acc = 0.0;
                for (int i = 0; i < points; ++i)
                {
                    const double w = kTwoPi * freqs[static_cast<size_t> (i)] / sr;
                    const double db = std::max (-60.0, 20.0 * std::log10 (std::max (1.0e-9, std::abs (biqResponse (bq, std::cos (w), std::sin (w), std::cos (2 * w), std::sin (2 * w))))));
                    const double e = db - target[static_cast<size_t> (i)];
                    acc += e * e;
                }
                return acc;
            };
            double lo = std::log (q * 0.3), hi = std::log (q * 3.0);
            constexpr double phi = 0.6180339887498949;
            double c = hi - phi * (hi - lo), d = lo + phi * (hi - lo);
            double fc = cost (std::exp (c)), fd = cost (std::exp (d));
            for (int it = 0; it < 22; ++it)
            {
                if (fc < fd) { hi = d; d = c; fd = fc; c = hi - phi * (hi - lo); fc = cost (std::exp (c)); }
                else         { lo = c; c = d; fc = fd; d = lo + phi * (hi - lo); fd = cost (std::exp (d)); }
            }
            return std::exp (0.5 * (lo + hi));
        }
        // --- Butterworth / Chebyshev -----------------------------------------------------------
        void addLowPassOrder (Cascade& c, int order, double beta, double qMul)
        {
            if (order <= 0)
                return;
            const int pairs = order / 2;
            for (int k = 1; k <= pairs; ++k)
            {
                const double theta = (2.0 * k - 1.0) * kPi / (2.0 * order);
                double qk = 1.0 / (2.0 * std::sin (theta));
                if (k == 1)
                    qk *= qMul;   // the highest-Q section carries the resonance
                c.add (second (0, 0, 1, 1, 1.0 / qk, 1, beta));
            }
            if (order % 2 == 1)
                c.add (first (0, 1, 1, 1, beta));
        }
        void addHighPassOrder (Cascade& c, int order, double beta, double qMul)
        {
            if (order <= 0)
                return;
            const int pairs = order / 2;
            for (int k = 1; k <= pairs; ++k)
            {
                const double theta = (2.0 * k - 1.0) * kPi / (2.0 * order);
                double qk = 1.0 / (2.0 * std::sin (theta));
                if (k == 1)
                    qk *= qMul;
                c.add (second (1, 0, 0, 1, 1.0 / qk, 1, beta));
            }
            if (order % 2 == 1)
                c.add (first (1, 0, 1, 1, beta));
        }
        /** 14th order Chebyshev I (0.1 dB ripple): the brickwall (> 80 dB down within half an octave). */
        void addChebyshev (Cascade& c, bool highPass, double beta)
        {
            constexpr int order = 14;
            const double eps = std::sqrt (std::pow (10.0, 0.01) - 1.0);
            const double a = std::asinh (1.0 / eps) / order;
            const double scale = 1.0 / std::sqrt (1.0 + eps * eps);   // even order: DC sits in a ripple trough
            for (int k = 1; k <= order / 2; ++k)
            {
                const double theta = (2.0 * k - 1.0) * kPi / (2.0 * order);
                const double sigma = std::sinh (a) * std::sin (theta);
                const double omega = std::cosh (a) * std::cos (theta);
                const double wn2 = sigma * sigma + omega * omega;
                const double g = k == 1 ? scale : 1.0;
                if (! highPass)
                    c.add (second (0, 0, wn2 * g, 1, 2.0 * sigma, wn2, beta));
                else
                    c.add (second (g, 0, 0, 1, 2.0 * sigma / wn2, 1.0 / wn2, beta));
            }
        }

        // --- Shelf / all pass built from 6 dB/oct units -----------------------------------------
        void addShelfOrder (Cascade& c, bool low, int units, double totalDb, double q, double beta)
        {
            if (units <= 0 || std::abs (totalDb) < 1.0e-6)
                return;
            const double perUnit = totalDb / units;
            for (int i = 0; i < units / 2; ++i)
            {
                const double A = std::pow (10.0, 2.0 * perUnit / 40.0);
                const double r = std::sqrt (A) / q;
                if (low)
                    c.add (second (A, A * r, A * A, A, r, 1.0, beta));    // A (s^2 + r s + A) / (A s^2 + r s + 1)
                else
                    c.add (second (A * A, A * r, A, 1.0, r, A, beta));    // A (A s^2 + r s + 1) / (s^2 + r s + A)
            }
            if (units % 2 == 1)
            {
                const double A = std::pow (10.0, perUnit / 40.0);
                if (low)
                    c.add (first (1.0, A, 1.0, 1.0 / A, beta));           // (s + A) / (s + 1/A)
                else
                    c.add (first (A, 1.0, 1.0 / A, 1.0, beta));           // (A s + 1) / (s / A + 1)
            }
        }
        void addAllPassOrder (Cascade& c, int units, double q, double beta)
        {
            for (int i = 0; i < units / 2; ++i)
                c.add (second (1, -1.0 / q, 1, 1, 1.0 / q, 1, beta));
            if (units % 2 == 1)
                c.add (first (1, -1, 1, 1, beta));
        }

        void addPeak (Cascade& c, double gainDb, double q, double beta)
        {
            const double A = std::pow (10.0, gainDb / 40.0);
            c.add (second (1, A / q, 1, 1, 1.0 / (A * q), 1, beta));
        }
        void addNotch (Cascade& c, double q, double beta) { c.add (second (1, 0, 1, 1, 1.0 / q, 1, beta)); }
        void addBandPass (Cascade& c, double q, double beta) { c.add (second (0, 1.0 / q, 0, 1, 1.0 / q, 1, beta)); }

        /** Five wide first-order tilts two octaves apart: a straight dB-per-octave tilt about f0. */
        void addFlatTilt (Cascade& c, double f0, double totalDb, double sr)
        {
            if (std::abs (totalDb) < 1.0e-6)
                return;
            const double stepDb = totalDb / 5.0;
            for (int i = -2; i <= 2; ++i)
            {
                const double fc = std::clamp (f0 * std::pow (4.0, i), 5.0, 0.45 * sr);
                const double A = std::pow (10.0, stepDb / 40.0);
                c.add (first (A, 1.0, 1.0, A, betaFor (fc, sr)));          // (A s + 1) / (s + A): 1/A at DC, A at HF, unity at fc
            }
        }

        [[nodiscard]] inline double slopeUnits (double slope) noexcept { return std::clamp (slope / 6.0, 0.0, 16.0); }

        /** Builds a band's cascade variants for the effective gain at the given design rate. */
        void designBand (const BandParams& b, double gainDb, bool gainQ, double sr, bool compensate, BandFilter& out)
        {
            out = BandFilter {};
            const double f0 = std::clamp (static_cast<double> (b.freq), kMinFreq, std::min (kMaxFreq, 0.4975 * sr));
            const double beta = betaFor (f0, sr);
            double q = std::clamp (static_cast<double> (b.q), 0.025, 40.0);
            const float eff = effectiveSlope (b.shape, b.slope);

            switch (b.shape)
            {
                case Shape::bell:
                case Shape::notch:
                case Shape::bandPass:
                {
                    if (b.shape == Shape::bell && gainQ)
                        q *= 1.0 + std::abs (gainDb) / 50.0;
                    const double x = std::clamp (std::max (b.shape == Shape::bandPass ? 12.0 : 12.0, static_cast<double> (eff)) / 12.0, 1.0, 8.0);
                    const int lo = static_cast<int> (std::floor (x));
                    out.key = lo;
                    out.t = lo >= 8 ? 0.0f : static_cast<float> (x - lo);
                    for (int pass = 0; pass < 2; ++pass)
                    {
                        const int k = lo + pass;
                        if (pass == 1 && out.t <= 0.0f)
                            break;
                        auto& c = pass == 0 ? out.a : out.b;
                        const double qk = k == 1 ? q : q * std::sqrt (std::max (1.0e-6, std::pow (2.0, 1.0 / k) - 1.0));
                        const double qd = compensate ? compensatedQ (b.shape, f0, qk, gainDb / k, sr) : qk;
                        for (int i = 0; i < k; ++i)
                        {
                            if (b.shape == Shape::bell)         addPeak (c, gainDb / k, qd, beta);
                            else if (b.shape == Shape::notch)   addNotch (c, qd, beta);
                            else                                addBandPass (c, qd, beta);
                        }
                    }
                    break;
                }
                case Shape::lowCut:
                case Shape::highCut:
                {
                    const bool hp = b.shape == Shape::lowCut;
                    if (eff >= brickwallSlope)
                    {
                        out.key = 100;
                        addChebyshev (out.a, hp, beta);
                        break;
                    }
                    const double u = slopeUnits (eff);
                    const int lo = std::min (16, static_cast<int> (std::floor (u)));
                    out.key = lo;
                    out.t = lo >= 16 ? 0.0f : static_cast<float> (u - lo);
                    for (int pass = 0; pass < 2; ++pass)
                    {
                        if (pass == 1 && out.t <= 0.0f)
                            break;
                        auto& c = pass == 0 ? out.a : out.b;
                        const int order = lo + pass;
                        if (hp) addHighPassOrder (c, order, beta, q);
                        else    addLowPassOrder (c, order, beta, q);
                    }
                    break;
                }
                case Shape::lowShelf:
                case Shape::highShelf:
                case Shape::tiltShelf:
                case Shape::allPass:
                {
                    const double u = std::clamp (static_cast<double> (eff) / 6.0, 1.0, 16.0);
                    const int lo = std::min (16, static_cast<int> (std::floor (u)));
                    out.key = lo;
                    out.t = lo >= 16 ? 0.0f : static_cast<float> (u - lo);
                    const double qs = 0.70710678118654752 * q;
                    for (int pass = 0; pass < 2; ++pass)
                    {
                        if (pass == 1 && out.t <= 0.0f)
                            break;
                        auto& c = pass == 0 ? out.a : out.b;
                        const int units = lo + pass;
                        if (b.shape == Shape::lowShelf)       addShelfOrder (c, true, units, gainDb, qs, beta);
                        else if (b.shape == Shape::highShelf) addShelfOrder (c, false, units, gainDb, qs, beta);
                        else if (b.shape == Shape::tiltShelf)
                        {
                            addShelfOrder (c, true, units, -0.5 * gainDb, qs, beta);
                            addShelfOrder (c, false, units, 0.5 * gainDb, qs, beta);
                        }
                        else addAllPassOrder (c, units, qs, beta);
                    }
                    break;
                }
                case Shape::flatTilt:
                    out.key = 0;
                    addFlatTilt (out.a, f0, gainDb, sr);
                    break;
            }
        }

        [[nodiscard]] std::complex<double> cascadeResponse (const Cascade& c, double w) noexcept
        {
            const double cw = std::cos (w), sw = std::sin (w), c2 = std::cos (2.0 * w), s2 = std::sin (2.0 * w);
            std::complex<double> h (1.0, 0.0);
            for (int i = 0; i < c.n; ++i)
                h *= biqResponse (c.s[static_cast<size_t> (i)], cw, sw, c2, s2);
            return h;
        }
        [[nodiscard]] std::complex<double> filterResponse (const BandFilter& f, double freq, double sr) noexcept
        {
            const double w = kTwoPi * std::clamp (freq, 0.01, 0.4999 * sr) / sr;
            const auto ha = cascadeResponse (f.a, w);
            if (f.t <= 0.0f)
                return ha;
            const auto hb = cascadeResponse (f.b, w);
            return ha * (1.0 - static_cast<double> (f.t)) + hb * static_cast<double> (f.t);
        }

        /** The rate a mode designs at: zero latency at the host rate (with cramping compensation), the others at 4x. */
        [[nodiscard]] inline double designRate (int mode, double sr) noexcept { return mode == 0 ? sr : sr * kOs; }
    }

    // =========================================================================================
    float effectiveSlope (Shape s, float slope) noexcept
    {
        slope = std::isfinite (slope) ? slope : 12.0f;
        switch (s)
        {
            case Shape::bell:
            case Shape::notch:     return std::clamp (slope, 12.0f, 96.0f);
            case Shape::lowShelf:
            case Shape::highShelf:
            case Shape::tiltShelf:
            case Shape::allPass:   return std::clamp (slope, 6.0f, 96.0f);
            case Shape::lowCut:
            case Shape::highCut:   return slope >= brickwallSlope ? 97.0f : std::clamp (slope, 0.0f, 96.0f);
            case Shape::bandPass:
            case Shape::flatTilt:  return std::clamp (slope, 0.0f, 96.0f);
        }
        return slope;
    }

    int linearPhaseLatencyAt441 (int resolution) noexcept
    {
        static constexpr int table[resolutionCount] { 3072, 5120, 9216, 17408, 66560 };
        return table[std::clamp (resolution, 0, resolutionCount - 1)];
    }
    int linearPhaseLatency (int resolution, double sampleRate) noexcept
    {
        const int base = linearPhaseLatencyAt441 (resolution);
        if (! (sampleRate > 0.0))
            return base;
        return std::max (base, static_cast<int> (std::llround (base * sampleRate / 44100.0)));
    }

    double pointFrequency (int i, int points) noexcept
    {
        points = std::max (2, points);
        return 20.0 * std::pow (1000.0, std::clamp (i, 0, points - 1) / static_cast<double> (points - 1));
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec>& list = buildSpecs();
        return list;
    }

    // =========================================================================================
    // Analytical helpers
    namespace
    {
        [[nodiscard]] double bandMagnitudeDb (const BandParams& b, const GlobalParams& g, double freq, double sr)
        {
            if (! b.isOn())
                return 0.0;
            const double dsr = designRate (g.mode, sr);
            BandFilter bf;
            designBand (b, staticGainDb (b, g.gainScale), g.gainQ, dsr, g.mode == 0, bf);
            return 20.0 * std::log10 (std::max (1.0e-12, std::abs (filterResponse (bf, freq, dsr))));
        }

        [[nodiscard]] bool placementMatches (int bandPlace, int filter) noexcept { return filter < 0 || bandPlace == filter; }
    }

    double evaluateBandMagnitudeDb (const Effect& fx, int band, double freqHz, double sampleRate)
    {
        if (band < 0 || band >= bandCount)
            return 0.0;
        const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        return bandMagnitudeDb (readBand (fx, band), readGlobal (fx), freqHz, sr);
    }

    double evaluateMagnitudeDb (const Effect& fx, double freqHz, double sampleRate, int placementFilter)
    {
        const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        const auto g = readGlobal (fx);
        double sum = 0.0;
        for (int b = 0; b < bandCount; ++b)
        {
            const auto p = readBand (fx, b);
            if (p.isOn() && placementMatches (p.place, placementFilter))
                sum += bandMagnitudeDb (p, g, freqHz, sr);
        }
        return sum;
    }

    double autoGainMakeupDb (const Effect& fx, double sampleRate)
    {
        if (fx.param (autoGainIndex) < 0.5f)
            return 0.0;
        const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        const auto g = readGlobal (fx);
        std::array<BandParams, bandCount> bands;
        std::array<BandFilter, bandCount> filters;
        std::array<bool, bandCount> on {};
        const double dsr = designRate (g.mode, sr);
        for (int b = 0; b < bandCount; ++b)
        {
            bands[static_cast<size_t> (b)] = readBand (fx, b);
            const auto& p = bands[static_cast<size_t> (b)];
            on[static_cast<size_t> (b)] = p.isOn() && p.place != static_cast<int> (Place::lfe);
            if (on[static_cast<size_t> (b)])
                designBand (p, staticGainDb (p, g.gainScale), g.gainQ, dsr, g.mode == 0, filters[static_cast<size_t> (b)]);
        }
        constexpr int points = 48;
        double acc = 0.0;
        for (int i = 0; i < points; ++i)
        {
            const double f = 50.0 * std::pow (200.0, i / static_cast<double> (points - 1));
            double db = 0.0;
            for (int b = 0; b < bandCount; ++b)
                if (on[static_cast<size_t> (b)])
                    db += 20.0 * std::log10 (std::max (1.0e-12, std::abs (filterResponse (filters[static_cast<size_t> (b)], f, dsr))));
            acc += db;
        }
        return std::clamp (-acc / points, -36.0, 36.0);
    }

    // -----------------------------------------------------------------------------------------
    double noteFrequency (int midiNote) noexcept
    {
        return 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
    }

    std::optional<double> parseFrequencyText (std::string_view text)
    {
        auto trim = [] (std::string_view s)
        {
            while (! s.empty() && std::isspace (static_cast<unsigned char> (s.front()))) s.remove_prefix (1);
            while (! s.empty() && std::isspace (static_cast<unsigned char> (s.back()))) s.remove_suffix (1);
            return s;
        };
        text = trim (text);
        if (text.empty() || text.size() > 40)
            return std::nullopt;

        auto lower = [] (std::string_view s)
        {
            std::string r (s);
            for (auto& c : r) c = static_cast<char> (std::tolower (static_cast<unsigned char> (c)));
            return r;
        };

        // Plain number with an optional k / khz / hz suffix.
        {
            const std::string s (text);
            const char* begin = s.c_str();
            char* end = nullptr;
            if (std::isdigit (static_cast<unsigned char> (s[0])) || s[0] == '.')
            {
                const double v = std::strtod (begin, &end);
                if (end != begin && std::isfinite (v))
                {
                    std::string_view rest = trim (std::string_view (end));
                    const std::string suffix = lower (rest);
                    double mul = 0.0;
                    if (suffix.empty() || suffix == "hz") mul = 1.0;
                    else if (suffix == "k" || suffix == "khz") mul = 1000.0;
                    if (mul > 0.0)
                    {
                        const double hz = v * mul;
                        return hz > 0.0 ? std::optional<double> (hz) : std::nullopt;
                    }
                }
            }
        }

        // Note name: A-G, optional # or b, octave (may be negative), optional cents ("+13", " -5").
        {
            size_t i = 0;
            const char letter = static_cast<char> (std::toupper (static_cast<unsigned char> (text[i++])));
            if (letter < 'A' || letter > 'G')
                return std::nullopt;
            static constexpr int semis[7] { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
            int semi = semis[letter - 'A'];
            if (i < text.size() && (text[i] == '#' || text[i] == 'b' || text[i] == 'B'))
            {
                const bool flat = text[i] != '#';
                // 'b' is a flat only when an octave follows it.
                if (i + 1 < text.size() && (std::isdigit (static_cast<unsigned char> (text[i + 1])) || text[i + 1] == '-'))
                {
                    semi += flat ? -1 : 1;
                    ++i;
                }
                else if (! flat)
                    return std::nullopt;
            }
            bool negOct = false;
            if (i < text.size() && text[i] == '-') { negOct = true; ++i; }
            if (i >= text.size() || ! std::isdigit (static_cast<unsigned char> (text[i])))
                return std::nullopt;
            int oct = 0;
            while (i < text.size() && std::isdigit (static_cast<unsigned char> (text[i])))
            {
                oct = oct * 10 + (text[i] - '0');
                if (oct > 20) return std::nullopt;
                ++i;
            }
            if (negOct) oct = -oct;
            double cents = 0.0;
            while (i < text.size() && std::isspace (static_cast<unsigned char> (text[i]))) ++i;
            if (i < text.size())
            {
                if (text[i] != '+' && text[i] != '-')
                    return std::nullopt;
                const bool neg = text[i] == '-';
                ++i;
                while (i < text.size() && std::isspace (static_cast<unsigned char> (text[i]))) ++i;
                const std::string rest (text.substr (i));
                const char* b = rest.c_str();
                char* e = nullptr;
                const double v = std::strtod (b, &e);
                if (e == b || ! std::isfinite (v))
                    return std::nullopt;
                const std::string tail = lower (trim (std::string_view (e)));
                if (! tail.empty() && tail != "c" && tail != "ct" && tail != "cents")
                    return std::nullopt;
                cents = neg ? -v : v;
            }
            const int midi = 12 * (oct + 1) + semi;
            const double hz = 440.0 * std::pow (2.0, (midi - 69 + cents / 100.0) / 12.0);
            return hz > 0.0 && std::isfinite (hz) ? std::optional<double> (hz) : std::nullopt;
        }
    }

    std::string noteNameForFrequency (double hz, int* centsOut)
    {
        static constexpr const char* names[12] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        if (! (hz > 0.0) || ! std::isfinite (hz))
        {
            if (centsOut) *centsOut = 0;
            return {};
        }
        const double exact = 69.0 + 12.0 * std::log2 (hz / 440.0);
        const int midi = static_cast<int> (std::lround (exact));
        if (centsOut)
            *centsOut = static_cast<int> (std::lround ((exact - midi) * 100.0));
        const int n = ((midi % 12) + 12) % 12;
        return std::string (names[n]) + std::to_string (midi / 12 - 1 - (midi < 0 && midi % 12 != 0 ? 1 : 0));
    }

    // -----------------------------------------------------------------------------------------
    // EQ Match
    namespace
    {
        using Cd = std::complex<double>;

        /** Analog magnitude (dB) of a fitted bell or 2nd-order shelf at f. */
        [[nodiscard]] double analogFitDb (const MatchBand& m, double f)
        {
            const double x = f / m.freqHz;
            const Cd s (0.0, x);
            const double A = std::pow (10.0, m.gainDb / 40.0);
            Cd h;
            if (m.shape == Shape::bell)
                h = (s * s + s * (A / m.q) + 1.0) / (s * s + s / (A * m.q) + 1.0);
            else
            {
                const double r = std::sqrt (A) / 0.7071;
                if (m.shape == Shape::lowShelf)
                    h = A * (s * s + s * r + A) / (A * s * s + s * r + 1.0);
                else
                    h = A * (A * s * s + s * r + 1.0) / (s * s + s * r + A);
            }
            return 20.0 * std::log10 (std::max (1.0e-9, std::abs (h)));
        }
    }

    std::vector<MatchBand> computeEqMatchBandsLog (const float* inputSpecDb, const float* refSpecDb, int numPoints, int maxBands)
    {
        std::vector<MatchBand> result;
        if (inputSpecDb == nullptr || refSpecDb == nullptr || numPoints < 16 || maxBands <= 0)
            return result;
        const int n = numPoints;
        std::vector<double> diff (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            const double a = std::isfinite (inputSpecDb[i]) ? inputSpecDb[i] : -120.0;
            const double b = std::isfinite (refSpecDb[i]) ? refSpecDb[i] : -120.0;
            diff[static_cast<size_t> (i)] = std::clamp (b - a, -40.0, 40.0);
        }
        // Smooth over about a third of an octave, then remove the overall level (match the shape, not the loudness).
        const double octPerPoint = std::log2 (1000.0) / (n - 1);
        const int half = std::max (1, static_cast<int> (std::lround (0.17 / octPerPoint)));
        std::vector<double> sm (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            double acc = 0.0; int cnt = 0;
            for (int j = std::max (0, i - half); j <= std::min (n - 1, i + half); ++j) { acc += diff[static_cast<size_t> (j)]; ++cnt; }
            sm[static_cast<size_t> (i)] = acc / cnt;
        }
        std::vector<double> mid;
        for (int i = 0; i < n; ++i)
        {
            const double f = pointFrequency (i, n);
            if (f >= 100.0 && f <= 10000.0) mid.push_back (sm[static_cast<size_t> (i)]);
        }
        double mean = 0.0;
        if (! mid.empty())
        {
            std::nth_element (mid.begin(), mid.begin() + static_cast<std::ptrdiff_t> (mid.size() / 2), mid.end());
            mean = mid[mid.size() / 2];
        }
        for (auto& v : sm) v -= mean;

        const int shelfSpan = std::max (4, static_cast<int> (std::lround (1.5 / octPerPoint)));
        for (int it = 0; it < maxBands; ++it)
        {
            int best = 0;
            for (int i = 1; i < n; ++i)
                if (std::abs (sm[static_cast<size_t> (i)]) > std::abs (sm[static_cast<size_t> (best)]))
                    best = i;
            const double peak = sm[static_cast<size_t> (best)];
            if (std::abs (peak) < 1.0)
                break;
            const double halfLevel = 0.5 * std::abs (peak);
            int lo = best, hi = best;
            auto stays = [&] (int j) { return sm[static_cast<size_t> (j)] * peak > 0.0 && std::abs (sm[static_cast<size_t> (j)]) >= halfLevel; };
            while (lo > 0 && stays (lo - 1)) --lo;
            while (hi < n - 1 && stays (hi + 1)) ++hi;
            MatchBand m;
            m.gainDb = std::clamp (peak, -18.0, 18.0);
            const bool edgeLow = best < shelfSpan / 3 && hi - best >= shelfSpan;
            const bool edgeHigh = best > n - 1 - shelfSpan / 3 && best - lo >= shelfSpan;
            if (edgeLow)
            {
                m.shape = Shape::lowShelf;
                m.freqHz = pointFrequency (std::min (n - 1, hi), n);
                m.q = 0.7071;
            }
            else if (edgeHigh)
            {
                m.shape = Shape::highShelf;
                m.freqHz = pointFrequency (lo, n);
                m.q = 0.7071;
            }
            else
            {
                m.shape = Shape::bell;
                m.freqHz = pointFrequency (best, n);
                const double bwOct = std::max (octPerPoint, (hi - lo + 1) * octPerPoint);
                m.q = std::clamp (1.0 / (2.0 * std::sinh (std::log (2.0) / 2.0 * bwOct)), 0.3, 8.0);
            }
            result.push_back (m);
            for (int i = 0; i < n; ++i)
                sm[static_cast<size_t> (i)] -= analogFitDb (m, pointFrequency (i, n));
        }
        std::sort (result.begin(), result.end(), [] (const MatchBand& a, const MatchBand& b) { return a.freqHz < b.freqHz; });
        return result;
    }

    std::vector<MatchBand> computeEqMatchBands (const float* inputSpecDb, const float* refSpecDb, int numBins, double sampleRate, int maxBands)
    {
        if (inputSpecDb == nullptr || refSpecDb == nullptr || numBins < 8 || ! (sampleRate > 0.0))
            return {};
        std::array<float, spectrumPoints> a {}, r {};
        const double binHz = sampleRate * 0.5 / (numBins - 1);
        for (int i = 0; i < spectrumPoints; ++i)
        {
            const double f = pointFrequency (i);
            const double fLo = f * std::pow (2.0, -0.5 * std::log2 (1000.0) / (spectrumPoints - 1));
            const double fHi = f * std::pow (2.0, 0.5 * std::log2 (1000.0) / (spectrumPoints - 1));
            const int kLo = std::clamp (static_cast<int> (std::ceil (fLo / binHz)), 0, numBins - 1);
            const int kHi = std::clamp (static_cast<int> (std::floor (fHi / binHz)), 0, numBins - 1);
            if (kHi >= kLo)
            {
                double accA = 0.0, accR = 0.0;
                for (int k = kLo; k <= kHi; ++k) { accA += inputSpecDb[k]; accR += refSpecDb[k]; }
                a[static_cast<size_t> (i)] = static_cast<float> (accA / (kHi - kLo + 1));
                r[static_cast<size_t> (i)] = static_cast<float> (accR / (kHi - kLo + 1));
            }
            else
            {
                const double pos = std::clamp (f / binHz, 0.0, static_cast<double> (numBins - 1));
                const int k0 = static_cast<int> (std::floor (pos));
                const int k1 = std::min (numBins - 1, k0 + 1);
                const double t = pos - k0;
                a[static_cast<size_t> (i)] = static_cast<float> (inputSpecDb[k0] * (1 - t) + inputSpecDb[k1] * t);
                r[static_cast<size_t> (i)] = static_cast<float> (refSpecDb[k0] * (1 - t) + refSpecDb[k1] * t);
            }
        }
        return computeEqMatchBandsLog (a.data(), r.data(), spectrumPoints, maxBands);
    }

    int applyMatchBands (Effect& fx, const std::vector<MatchBand>& bands)
    {
        int written = 0;
        size_t next = 0;
        for (int b = 0; b < bandCount && next < bands.size(); ++b)
        {
            if (ichoice (fx, bandParam (b, bEnabled), 0, 2, 0) != 0)
                continue;
            const auto& m = bands[next++];
            fx.setParam (bandParam (b, bShape), static_cast<float> (static_cast<int> (m.shape)));
            fx.setParam (bandParam (b, bFreq), static_cast<float> (std::clamp (m.freqHz, 10.0, 30000.0)));
            fx.setParam (bandParam (b, bGain), static_cast<float> (std::clamp (m.gainDb, -30.0, 30.0)));
            fx.setParam (bandParam (b, bQ), static_cast<float> (std::clamp (m.q, 0.025, 40.0)));
            fx.setParam (bandParam (b, bSlope), m.shape == Shape::bell ? 12.0f : 12.0f);
            fx.setParam (bandParam (b, bPlace), 0.0f);
            fx.setParam (bandParam (b, bEnabled), 1.0f);
            ++written;
        }
        return written;
    }

    void computeCollisions (const float* a, const float* b, int points, float* out01) noexcept
    {
        if (a == nullptr || b == nullptr || out01 == nullptr)
            return;
        for (int i = 0; i < points; ++i)
        {
            const float la = a[i], lb = b[i];
            if (! std::isfinite (la) || ! std::isfinite (lb) || la < -75.0f || lb < -75.0f)
            {
                out01[i] = 0.0f;
                continue;
            }
            const float close = std::clamp (1.0f - std::fabs (la - lb) / 6.0f, 0.0f, 1.0f);
            const float loud = std::clamp ((std::min (la, lb) + 75.0f) / 30.0f, 0.0f, 1.0f);
            out01[i] = close * loud;
        }
    }

    // =========================================================================================
    // FFT (radix-2, interleaved complex floats). Tables are shared by every instance.
    namespace
    {
        class Fft
        {
        public:
            explicit Fft (int sizeLog2)
            {
                n = 1 << sizeLog2;
                cosT.resize (static_cast<size_t> (n / 2));
                sinT.resize (static_cast<size_t> (n / 2));
                rev.resize (static_cast<size_t> (n));
                for (int i = 0; i < n / 2; ++i)
                {
                    cosT[static_cast<size_t> (i)] = static_cast<float> (std::cos (kTwoPi * i / n));
                    sinT[static_cast<size_t> (i)] = static_cast<float> (std::sin (kTwoPi * i / n));
                }
                for (int i = 0; i < n; ++i)
                {
                    int r = 0;
                    for (int b = 0; b < sizeLog2; ++b)
                        if (i & (1 << b))
                            r |= 1 << (sizeLog2 - 1 - b);
                    rev[static_cast<size_t> (i)] = r;
                }
            }
            [[nodiscard]] int size() const noexcept { return n; }

            /** In place; forward is e^(-j...), inverse is the unnormalised conjugate transform. */
            void transform (float* d, bool inverse) const noexcept
            {
                for (int i = 0; i < n; ++i)
                {
                    const int j = rev[static_cast<size_t> (i)];
                    if (j > i)
                    {
                        std::swap (d[2 * i], d[2 * j]);
                        std::swap (d[2 * i + 1], d[2 * j + 1]);
                    }
                }
                const float sgn = inverse ? 1.0f : -1.0f;
                for (int len = 2; len <= n; len <<= 1)
                {
                    const int halfLen = len >> 1, step = n / len;
                    for (int i = 0; i < n; i += len)
                    {
                        for (int k = 0; k < halfLen; ++k)
                        {
                            const float wr = cosT[static_cast<size_t> (k * step)];
                            const float wi = sgn * sinT[static_cast<size_t> (k * step)];
                            float* a = d + 2 * (i + k);
                            float* b = d + 2 * (i + k + halfLen);
                            const float tr = b[0] * wr - b[1] * wi;
                            const float ti = b[0] * wi + b[1] * wr;
                            b[0] = a[0] - tr; b[1] = a[1] - ti;
                            a[0] += tr;       a[1] += ti;
                        }
                    }
                }
            }
        private:
            int n = 0;
            std::vector<float> cosT, sinT;
            std::vector<int> rev;
        };

        constexpr int kMinFftLog = 10, kMaxFftLog = 17;
        [[nodiscard]] const Fft& sharedFft (int log2n)
        {
            static const std::array<std::unique_ptr<Fft>, kMaxFftLog + 1> table = []
            {
                std::array<std::unique_ptr<Fft>, kMaxFftLog + 1> t;
                for (int l = kMinFftLog; l <= kMaxFftLog; ++l)
                    t[static_cast<size_t> (l)] = std::make_unique<Fft> (l);
                return t;
            }();
            return *table[static_cast<size_t> (std::clamp (log2n, kMinFftLog, kMaxFftLog))];
        }
        [[nodiscard]] int log2Of (int n) noexcept { int l = 0; while ((1 << l) < n) ++l; return l; }

        /** Zero-initialised storage that is only committed by the OS where it is written. */
        struct LazyBuffer
        {
            float* p = nullptr;
            size_t count = 0;
            LazyBuffer() = default;
            LazyBuffer (const LazyBuffer&) = delete;
            LazyBuffer& operator= (const LazyBuffer&) = delete;
            ~LazyBuffer() { std::free (p); }
            void allocate (size_t n)
            {
                std::free (p);
                p = static_cast<float*> (std::calloc (n, sizeof (float)));
                count = p != nullptr ? n : 0;
            }
        };
    }

    // =========================================================================================
    // Placement mapping
    namespace
    {
        struct PlaceMap
        {
            unsigned mask = 0;   ///< channels the band filters directly
            int ms = 0;          ///< 1: mid of channels 0/1, 2: side of channels 0/1 (mask then covers 0 and 1)
        };

        [[nodiscard]] PlaceMap mapPlacement (int place, int nch) noexcept
        {
            PlaceMap m;
            auto bit = [&] (int c) { if (c >= 0 && c < nch && c < kMaxChannels) m.mask |= 1u << c; };
            const auto p = static_cast<Place> (std::clamp (place, 0, placeCount - 1));
            if (nch <= 1)
            {
                switch (p)
                {
                    case Place::stereo: case Place::left: case Place::right: case Place::mid: case Place::all:
                    case Place::center: case Place::lr:
                        bit (0);
                        break;
                    default: break;
                }
                return m;
            }
            switch (p)
            {
                case Place::stereo: case Place::lr: bit (0); bit (1); break;
                case Place::left:   bit (0); break;
                case Place::right:  bit (1); break;
                case Place::mid:    m.ms = 1; bit (0); bit (1); break;
                case Place::side:   m.ms = 2; bit (0); bit (1); break;
                case Place::all:    for (int c = 0; c < nch; ++c) bit (c); break;
                case Place::center:
                    if (nch >= 6) bit (2);
                    else { m.ms = 1; bit (0); bit (1); }
                    break;
                case Place::lssRss: if (nch >= 6) { bit (4); bit (5); } break;
                case Place::lsrRsr: if (nch >= 12) { bit (6); bit (7); } break;
                case Place::lfe:    if (nch >= 6) bit (3); break;
                case Place::heights:
                    if (nch == 12) { for (int c = 8; c < 12; ++c) bit (c); }
                    else if (nch >= 16) { for (int c = 10; c < 16; ++c) bit (c); }
                    break;
            }
            return m;
        }

        // =====================================================================================
        // Linear phase FIR design (frequency sampling, zero phase, Blackman window)
        constexpr int kGridPoints = 1536;

        struct DesignInput
        {
            int count = 0;
            std::array<BandParams, bandCount> band {};
            std::array<double, bandCount> gainDb {};
            bool gainQ = false;
            double sr = 48000.0;
            int taps = 8192;
        };
        struct DesignResult
        {
            bool cross = false;
            bool rrSame = true;
        };
        struct DesignScratch
        {
            std::vector<float> spec, frame;
            std::vector<std::array<double, 4>> grid;
            void ensure (int maxTaps)
            {
                if (spec.size() < static_cast<size_t> (2 * maxTaps)) spec.assign (static_cast<size_t> (2 * maxTaps), 0.0f);
                if (frame.size() < static_cast<size_t> (2 * kFftN)) frame.assign (static_cast<size_t> (2 * kFftN), 0.0f);
                if (grid.size() < kGridPoints) grid.assign (kGridPoints, { 1.0, 0.0, 0.0, 1.0 });
            }
        };

        [[nodiscard]] inline size_t setIndex (int filter, int partition, int bin) noexcept
        {
            return (static_cast<size_t> (filter) * kMaxPartitions + static_cast<size_t> (partition)) * kBins * 2 + static_cast<size_t> (bin) * 2;
        }

        void designFir (const DesignInput& in, DesignScratch& sc, float* set, DesignResult& res)
        {
            const int taps = in.taps, P = taps / kBlock, half = taps / 2;
            const double fLo = 0.5, fHi = 0.5 * in.sr, logRatio = std::log (fHi / fLo);
            const double dsr = in.sr * kOs;
            for (auto& g : sc.grid) g = { 1.0, 0.0, 0.0, 1.0 };

            for (int bi = 0; bi < in.count; ++bi)
            {
                const auto& bp = in.band[static_cast<size_t> (bi)];
                const auto pm = mapPlacement (bp.place, 2);
                if (pm.mask == 0)
                    continue;
                BandFilter bf;
                designBand (bp, in.gainDb[static_cast<size_t> (bi)], in.gainQ, dsr, false, bf);
                for (int gi = 0; gi < kGridPoints; ++gi)
                {
                    const double f = fLo * std::exp (logRatio * gi / (kGridPoints - 1));
                    const double g = std::clamp (std::abs (filterResponse (bf, f, dsr)), 1.0e-7, 1.0e3);
                    double B00 = 1, B01 = 0, B10 = 0, B11 = 1;
                    if (pm.ms == 1)      { B00 = B11 = 0.5 * (g + 1.0); B01 = B10 = 0.5 * (g - 1.0); }
                    else if (pm.ms == 2) { B00 = B11 = 0.5 * (1.0 + g); B01 = B10 = 0.5 * (1.0 - g); }
                    else
                    {
                        if (pm.mask & 1u) B00 = g;
                        if (pm.mask & 2u) B11 = g;
                    }
                    auto& m = sc.grid[static_cast<size_t> (gi)];
                    const double a = m[0], b = m[1], c = m[2], d = m[3];
                    m[0] = B00 * a + B01 * c; m[1] = B00 * b + B01 * d;
                    m[2] = B10 * a + B11 * c; m[3] = B10 * b + B11 * d;
                }
            }
            res.cross = false;
            res.rrSame = true;
            for (const auto& m : sc.grid)
            {
                if (std::abs (m[1]) + std::abs (m[2]) > 1.0e-5) res.cross = true;
                if (std::abs (m[0] - m[3]) > 1.0e-6 * std::max (1.0, std::abs (m[0]))) res.rrSame = false;
            }

            const Fft& big = sharedFft (log2Of (taps));
            const Fft& small = sharedFft (log2Of (kFftN));
            auto value = [&] (int filter, int k)
            {
                const double f = static_cast<double> (k) * in.sr / taps;
                double pos = f <= fLo ? 0.0 : std::log (f / fLo) / logRatio * (kGridPoints - 1);
                pos = std::clamp (pos, 0.0, static_cast<double> (kGridPoints - 1) - 1.0e-9);
                const int i0 = static_cast<int> (pos);
                const double t = pos - i0;
                const auto& a = sc.grid[static_cast<size_t> (i0)];
                const auto& b = sc.grid[static_cast<size_t> (i0 + 1)];
                return static_cast<float> (a[static_cast<size_t> (filter)] * (1.0 - t) + b[static_cast<size_t> (filter)] * t);
            };

            const int filters[4] { 0, res.cross ? 1 : -1, res.cross ? 2 : -1, res.rrSame ? -1 : 3 };
            for (int fi = 0; fi < 4; ++fi)
            {
                if (filters[fi] < 0)
                    continue;
                float* spec = sc.spec.data();
                for (int k = 0; k <= half; ++k)
                {
                    const float v = value (fi, k);
                    spec[2 * k] = v; spec[2 * k + 1] = 0.0f;
                    if (k > 0 && k < half)
                    {
                        spec[2 * (taps - k)] = v; spec[2 * (taps - k) + 1] = 0.0f;
                    }
                }
                big.transform (spec, true);
                const float invTaps = 1.0f / static_cast<float> (taps);
                for (int p = 0; p < P; ++p)
                {
                    float* fr = sc.frame.data();
                    std::fill (fr, fr + 2 * kFftN, 0.0f);
                    for (int i = 0; i < kBlock; ++i)
                    {
                        const int n = p * kBlock + i;
                        const int src = (n - half + taps) % taps;
                        const double t = static_cast<double> (n) / (taps - 1);
                        const double w = 0.42 - 0.5 * std::cos (kTwoPi * t) + 0.08 * std::cos (2.0 * kTwoPi * t);
                        fr[2 * i] = spec[2 * src] * invTaps * static_cast<float> (w);
                    }
                    small.transform (fr, false);
                    std::memcpy (set + setIndex (fi, p, 0), fr, sizeof (float) * 2 * kBins);
                }
            }
        }

        // =====================================================================================
        /** Partitioned convolution of a stereo signal with a 2x2 matrix of linear phase filters. */
        class FirRuntime
        {
        public:
            void allocate()
            {
                for (auto& s : sets) s.allocate (static_cast<size_t> (4) * kMaxPartitions * kBins * 2);
                hist.allocate (static_cast<size_t> (2) * kMaxPartitions * kBins * 2);
            }
            [[nodiscard]] bool ok() const noexcept { return sets[0].p && sets[1].p && sets[2].p && hist.p; }

            void configure (int tapCount)
            {
                taps = tapCount;
                P = taps / kBlock;
                reset();
            }
            void reset() noexcept
            {
                for (auto* v : { &inL, &inR, &outL, &outR, &lastL, &lastR })
                    v->fill (0.0f);
                if (hist.p)
                    std::memset (hist.p, 0, sizeof (float) * 2 * kMaxPartitions * kBins * 2);
                pos = 0; slot = 0; fading = false; designed = false;
                cur = 0; prev = 1; stage = 2;
                makeIdentity (sets[0].p);
                flags[0] = { false, true };
            }
            [[nodiscard]] bool hasDesign() const noexcept { return designed; }
            [[nodiscard]] float* stageBuffer() noexcept { return sets[static_cast<size_t> (stage)].p; }
            [[nodiscard]] int partitions() const noexcept { return P; }

            /** Makes the staged design current; the previous one fades out over the next block. */
            void installStage (const DesignResult& r) noexcept
            {
                flags[static_cast<size_t> (stage)] = r;
                const int oldPrev = prev;
                prev = cur;
                cur = stage;
                stage = oldPrev;
                fading = designed;
                designed = true;
            }

            void process (float* l, float* r, int n) noexcept
            {
                for (int i = 0; i < n; ++i)
                {
                    const auto k = static_cast<size_t> (pos);
                    inL[k] = l[i]; inR[k] = r[i];
                    l[i] = outL[k]; r[i] = outR[k];
                    if (++pos == kBlock)
                    {
                        pos = 0;
                        runBlock();
                    }
                }
            }

        private:
            void makeIdentity (float* set) noexcept
            {
                if (set == nullptr)
                    return;
                for (int f = 0; f < 4; ++f)
                    for (int p = 0; p < P; ++p)
                        std::memset (set + setIndex (f, p, 0), 0, sizeof (float) * 2 * kBins);
                float* h = set + setIndex (0, P / 2, 0);
                for (int k = 0; k < kBins; ++k) { h[2 * k] = 1.0f; h[2 * k + 1] = 0.0f; }
            }

            void accumulate (const float* set, const DesignResult& fl, float* accL, float* accR) noexcept
            {
                std::memset (accL, 0, sizeof (float) * 2 * kBins);
                std::memset (accR, 0, sizeof (float) * 2 * kBins);
                for (int p = 0; p < P; ++p)
                {
                    const size_t hs = static_cast<size_t> ((slot + p) % P);
                    const float* xl = hist.p + (0 * static_cast<size_t> (kMaxPartitions) + hs) * kBins * 2;
                    const float* xr = hist.p + (1 * static_cast<size_t> (kMaxPartitions) + hs) * kBins * 2;
                    const float* hll = set + setIndex (0, p, 0);
                    const float* hrr = fl.rrSame ? hll : set + setIndex (3, p, 0);
                    for (int k = 0; k < kBins; ++k)
                    {
                        const float lr = xl[2 * k], li = xl[2 * k + 1], rr = xr[2 * k], ri = xr[2 * k + 1];
                        const float ar = hll[2 * k], ai = hll[2 * k + 1];
                        accL[2 * k]     += lr * ar - li * ai;
                        accL[2 * k + 1] += lr * ai + li * ar;
                        const float br = hrr[2 * k], bi = hrr[2 * k + 1];
                        accR[2 * k]     += rr * br - ri * bi;
                        accR[2 * k + 1] += rr * bi + ri * br;
                    }
                    if (fl.cross)
                    {
                        const float* hlr = set + setIndex (1, p, 0);   // right into left
                        const float* hrl = set + setIndex (2, p, 0);   // left into right
                        for (int k = 0; k < kBins; ++k)
                        {
                            const float lr = xl[2 * k], li = xl[2 * k + 1], rr = xr[2 * k], ri = xr[2 * k + 1];
                            const float cr = hlr[2 * k], ci = hlr[2 * k + 1];
                            accL[2 * k]     += rr * cr - ri * ci;
                            accL[2 * k + 1] += rr * ci + ri * cr;
                            const float dr = hrl[2 * k], di = hrl[2 * k + 1];
                            accR[2 * k]     += lr * dr - li * di;
                            accR[2 * k + 1] += lr * di + li * dr;
                        }
                    }
                }
            }

            void toTime (const float* specL, const float* specR, float* z) noexcept
            {
                for (int k = 0; k < kBins; ++k)
                {
                    z[2 * k]     = specL[2 * k] - specR[2 * k + 1];
                    z[2 * k + 1] = specL[2 * k + 1] + specR[2 * k];
                    if (k > 0 && k < kBlock)
                    {
                        z[2 * (kFftN - k)]     = specL[2 * k] + specR[2 * k + 1];
                        z[2 * (kFftN - k) + 1] = -specL[2 * k + 1] + specR[2 * k];
                    }
                }
                sharedFft (log2Of (kFftN)).transform (z, true);
            }

            void runBlock() noexcept
            {
                const Fft& f = sharedFft (log2Of (kFftN));
                for (int i = 0; i < kBlock; ++i)
                {
                    frame[static_cast<size_t> (2 * i)] = lastL[static_cast<size_t> (i)];
                    frame[static_cast<size_t> (2 * i + 1)] = lastR[static_cast<size_t> (i)];
                    frame[static_cast<size_t> (2 * (kBlock + i))] = inL[static_cast<size_t> (i)];
                    frame[static_cast<size_t> (2 * (kBlock + i) + 1)] = inR[static_cast<size_t> (i)];
                }
                lastL = inL; lastR = inR;
                f.transform (frame.data(), false);
                slot = (slot + P - 1) % P;
                float* hl = hist.p + (0 * static_cast<size_t> (kMaxPartitions) + static_cast<size_t> (slot)) * kBins * 2;
                float* hr = hist.p + (1 * static_cast<size_t> (kMaxPartitions) + static_cast<size_t> (slot)) * kBins * 2;
                for (int k = 0; k < kBins; ++k)
                {
                    const int nk = (kFftN - k) % kFftN;
                    const float a = frame[static_cast<size_t> (2 * k)], b = frame[static_cast<size_t> (2 * k + 1)];
                    const float c = frame[static_cast<size_t> (2 * nk)], d = frame[static_cast<size_t> (2 * nk + 1)];
                    hl[2 * k] = 0.5f * (a + c);  hl[2 * k + 1] = 0.5f * (b - d);
                    hr[2 * k] = 0.5f * (b + d);  hr[2 * k + 1] = 0.5f * (c - a);
                }
                accumulate (sets[static_cast<size_t> (cur)].p, flags[static_cast<size_t> (cur)], yl.data(), yr.data());
                toTime (yl.data(), yr.data(), frame.data());
                const float scale = 1.0f / static_cast<float> (kFftN);
                if (fading)
                {
                    accumulate (sets[static_cast<size_t> (prev)].p, flags[static_cast<size_t> (prev)], yl.data(), yr.data());
                    toTime (yl.data(), yr.data(), zPrev.data());
                    for (int i = 0; i < kBlock; ++i)
                    {
                        const float w = (static_cast<float> (i) + 0.5f) / kBlock;
                        const size_t o = static_cast<size_t> (2 * (kBlock + i));
                        outL[static_cast<size_t> (i)] = (frame[o] * w + zPrev[o] * (1.0f - w)) * scale;
                        outR[static_cast<size_t> (i)] = (frame[o + 1] * w + zPrev[o + 1] * (1.0f - w)) * scale;
                    }
                    fading = false;
                }
                else
                {
                    for (int i = 0; i < kBlock; ++i)
                    {
                        const size_t o = static_cast<size_t> (2 * (kBlock + i));
                        outL[static_cast<size_t> (i)] = frame[o] * scale;
                        outR[static_cast<size_t> (i)] = frame[o + 1] * scale;
                    }
                }
            }

            std::array<LazyBuffer, 3> sets;
            LazyBuffer hist;
            std::array<DesignResult, 3> flags {};
            int cur = 0, prev = 1, stage = 2;
            int taps = 8192, P = 8, pos = 0, slot = 0;
            bool fading = false, designed = false;
            std::array<float, kBlock> inL {}, inR {}, outL {}, outR {}, lastL {}, lastR {};
            std::array<float, 2 * kFftN> frame {}, zPrev {};
            std::array<float, 2 * kBins> yl {}, yr {};
        };
    }

    namespace
    {
        // =====================================================================================
        /** Spectral dynamics: a 2048-point STFT (75 % overlap, sqrt-Hann windows) that gives every spectral band a
            per-bin dynamic gain. Latency is exactly kSpecN samples. */
        class SpectralStage
        {
        public:
            static constexpr int latency = kSpecN;

            void prepare (double sr)
            {
                sampleRate = sr;
                window.resize (kSpecN);
                for (int j = 0; j < kSpecN; ++j)
                    window[static_cast<size_t> (j)] = static_cast<float> (std::sin (kPi * j / kSpecN));
                ringL.assign (kSpecN, 0.0f); ringR = ringL; ringS = ringL; outL = ringL; outR = ringL;
                z.assign (2 * kSpecN, 0.0f);
                z2.assign (2 * kSpecN, 0.0f);
                xl.assign (2 * kSpecBins, 0.0f); xr = xl; xs = xl;
                for (auto* v : { &magL, &magR, &magM, &magS, &magA, &magSc, &lvl, &amt, &mask, &pref, &gLL, &gLR, &gRL, &gRR })
                    v->assign (kSpecBins + 1, 0.0f);
                gain.assign (static_cast<size_t> (bandCount) * kSpecBins, 0.0f);
                binDb.assign (kSpecBins, 0.0f);
                reset();
            }
            void reset() noexcept
            {
                std::fill (ringL.begin(), ringL.end(), 0.0f); std::fill (ringR.begin(), ringR.end(), 0.0f);
                std::fill (ringS.begin(), ringS.end(), 0.0f);
                std::fill (outL.begin(), outL.end(), 0.0f); std::fill (outR.begin(), outR.end(), 0.0f);
                std::fill (gain.begin(), gain.end(), 0.0f);
                w = 0; cnt = 0;
                for (auto& g : bandActivity) g = 0.0f;
            }

            /** Snapshot of the bands (smoothed values) the next frames use. */
            void setBands (const std::array<BandParams, bandCount>& b, const std::array<bool, bandCount>& on, double gainScaleUnused) noexcept
            {
                bands = b; active = on; (void) gainScaleUnused;
            }

            /** Pushes `n` samples through in place; sc (optional) is the mono external side-chain. */
            void process (float* l, float* r, const float* sc, int n) noexcept
            {
                for (int i = 0; i < n; ++i)
                {
                    const auto widx = static_cast<size_t> (w);
                    ringL[widx] = l[i]; ringR[widx] = r[i]; ringS[widx] = sc != nullptr ? sc[i] : 0.5f * (l[i] + r[i]);
                    l[i] = outL[widx]; r[i] = outR[widx];
                    outL[widx] = 0.0f; outR[widx] = 0.0f;
                    w = (w + 1) & (kSpecN - 1);
                    if (++cnt == kSpecHop)
                    {
                        cnt = 0;
                        frame (sc != nullptr);
                    }
                }
            }

            float bandActivity[bandCount] {};   ///< largest |gain| (dB, signed) each band moves now

        private:
            [[nodiscard]] static float lin (float db) noexcept { return std::exp (0.11512925465f * db); }

            void frame (bool haveSc) noexcept
            {
                const Fft& f = sharedFft (log2Of (kSpecN));
                const float norm = 1.0f / (0.5f * kSpecN * 0.63662f);   // full-scale sine -> 1.0
                for (int j = 0; j < kSpecN; ++j)
                {
                    const auto idx = static_cast<size_t> ((w + j) & (kSpecN - 1));
                    z[static_cast<size_t> (2 * j)] = ringL[idx] * window[static_cast<size_t> (j)];
                    z[static_cast<size_t> (2 * j + 1)] = ringR[idx] * window[static_cast<size_t> (j)];
                }
                f.transform (z.data(), false);
                for (int k = 0; k < kSpecBins; ++k)
                {
                    const int nk = (kSpecN - k) % kSpecN;
                    const float a = z[static_cast<size_t> (2 * k)], b = z[static_cast<size_t> (2 * k + 1)];
                    const float c = z[static_cast<size_t> (2 * nk)], d = z[static_cast<size_t> (2 * nk + 1)];
                    xl[static_cast<size_t> (2 * k)] = 0.5f * (a + c); xl[static_cast<size_t> (2 * k + 1)] = 0.5f * (b - d);
                    xr[static_cast<size_t> (2 * k)] = 0.5f * (b + d); xr[static_cast<size_t> (2 * k + 1)] = 0.5f * (c - a);
                }
                bool needSc = false;
                for (int b = 0; b < bandCount; ++b)
                    if (active[static_cast<size_t> (b)] && bands[static_cast<size_t> (b)].extSc)
                        needSc = true;
                if (needSc && haveSc)
                {
                    for (int j = 0; j < kSpecN; ++j)
                    {
                        const auto idx = static_cast<size_t> ((w + j) & (kSpecN - 1));
                        z2[static_cast<size_t> (2 * j)] = ringS[idx] * window[static_cast<size_t> (j)];
                        z2[static_cast<size_t> (2 * j + 1)] = 0.0f;
                    }
                    f.transform (z2.data(), false);
                    for (int k = 0; k < kSpecBins; ++k)
                        magSc[static_cast<size_t> (k)] = std::hypot (z2[static_cast<size_t> (2 * k)], z2[static_cast<size_t> (2 * k + 1)]) * norm;
                }
                else
                    std::fill (magSc.begin(), magSc.end(), 0.0f);
                for (int k = 0; k < kSpecBins; ++k)
                {
                    const float lr = xl[static_cast<size_t> (2 * k)], li = xl[static_cast<size_t> (2 * k + 1)];
                    const float rr = xr[static_cast<size_t> (2 * k)], ri = xr[static_cast<size_t> (2 * k + 1)];
                    const float ml = std::hypot (lr, li), mr = std::hypot (rr, ri);
                    magL[static_cast<size_t> (k)] = ml * norm;
                    magR[static_cast<size_t> (k)] = mr * norm;
                    magM[static_cast<size_t> (k)] = 0.5f * std::hypot (lr + rr, li + ri) * norm;
                    magS[static_cast<size_t> (k)] = 0.5f * std::hypot (lr - rr, li - ri) * norm;
                    magA[static_cast<size_t> (k)] = std::sqrt (0.5f * (ml * ml + mr * mr)) * norm;
                    gLL[static_cast<size_t> (k)] = 1.0f; gLR[static_cast<size_t> (k)] = 0.0f;
                    gRL[static_cast<size_t> (k)] = 0.0f; gRR[static_cast<size_t> (k)] = 1.0f;
                }

                const double hopSec = static_cast<double> (kSpecHop) / sampleRate;
                for (int b = 0; b < bandCount; ++b)
                {
                    bandActivity[b] = 0.0f;
                    auto* gb = gain.data() + static_cast<size_t> (b) * kSpecBins;
                    const auto& p = bands[static_cast<size_t> (b)];
                    const bool on = active[static_cast<size_t> (b)] && p.spectral && spectralCapable (p.shape);
                    if (! on)
                    {
                        std::fill (gb, gb + kSpecBins, 0.0f);
                        continue;
                    }
                    const auto pm = mapPlacement (p.place, 2);
                    const float* mag = &magA[0];
                    if (p.extSc && haveSc) mag = &magSc[0];
                    else if (p.place == static_cast<int> (Place::left)) mag = &magL[0];
                    else if (p.place == static_cast<int> (Place::right)) mag = &magR[0];
                    else if (pm.ms == 1) mag = &magM[0];
                    else if (pm.ms == 2) mag = &magS[0];

                    // Level per bin in dB, with the optional 3 dB/oct pre-tilt (flat for pink noise).
                    const double binHz = sampleRate / kSpecN;
                    for (int k = 0; k < kSpecBins; ++k)
                    {
                        float db = 20.0f * std::log10 (mag[k] + 1.0e-9f);
                        if (p.specTilt && k > 0)
                            db += 3.0f * static_cast<float> (std::log2 (std::max (1.0, k * binHz) / 1000.0));
                        lvl[static_cast<size_t> (k)] = db;
                    }
                    // Prefix sums for the local mean.
                    pref[0] = 0.0f;
                    for (int k = 0; k < kSpecBins; ++k)
                        pref[static_cast<size_t> (k + 1)] = pref[static_cast<size_t> (k)] + lvl[static_cast<size_t> (k)];
                    const int W = 2 + static_cast<int> (std::lround (p.density * 40.0f));
                    const bool autoThr = p.dynThresh > 0.5f;
                    for (int k = 0; k < kSpecBins; ++k)
                    {
                        float excess;
                        if (autoThr)
                        {
                            const int lo = std::max (0, k - W), hi = std::min (kSpecBins - 1, k + W);
                            const float mean = (pref[static_cast<size_t> (hi + 1)] - pref[static_cast<size_t> (lo)]) / static_cast<float> (hi - lo + 1);
                            excess = lvl[static_cast<size_t> (k)] - mean - (3.0f - 2.0f * p.density);
                        }
                        else
                            excess = lvl[static_cast<size_t> (k)] - p.dynThresh;
                        amt[static_cast<size_t> (k)] = std::clamp (excess / 6.0f, 0.0f, 1.0f);
                    }
                    if (! autoThr)
                    {
                        const int W2 = static_cast<int> (std::lround (p.density * 10.0f));
                        if (W2 > 0)
                        {
                            pref[0] = 0.0f;
                            for (int k = 0; k < kSpecBins; ++k)
                                pref[static_cast<size_t> (k + 1)] = pref[static_cast<size_t> (k)] + amt[static_cast<size_t> (k)];
                            for (int k = 0; k < kSpecBins; ++k)
                            {
                                const int lo = std::max (0, k - W2), hi = std::min (kSpecBins - 1, k + W2);
                                amt[static_cast<size_t> (k)] = (pref[static_cast<size_t> (hi + 1)] - pref[static_cast<size_t> (lo)]) / static_cast<float> (hi - lo + 1);
                            }
                        }
                    }
                    // Band frequency mask.
                    const double f0 = std::clamp (static_cast<double> (p.freq), 10.0, 0.45 * sampleRate);
                    const double bwOct = 2.0 * std::asinh (0.5 / std::max (0.1, static_cast<double> (p.q))) / std::log (2.0);
                    const double sigma = std::max (0.05, bwOct * std::log (2.0) / 2.355);
                    for (int k = 0; k < kSpecBins; ++k)
                    {
                        const double lf = std::log (std::max (1.0, k * binHz) / f0);
                        double m;
                        if (p.shape == Shape::bell)           m = std::exp (-0.5 * (lf / sigma) * (lf / sigma));
                        else if (p.shape == Shape::lowShelf)  m = 0.5 * (1.0 - std::tanh (2.5 * lf));
                        else                                  m = 0.5 * (1.0 + std::tanh (2.5 * lf));
                        mask[static_cast<size_t> (k)] = static_cast<float> (m);
                    }
                    const bool autoTime = std::abs (p.dynAttack - 0.5f) < 0.005f;
                    const double atkMs = autoTime ? 15.0 : 0.5 * std::pow (400.0, static_cast<double> (p.dynAttack));
                    const bool autoRel = std::abs (p.dynRelease - 0.5f) < 0.005f;
                    const double relMs = autoRel ? 120.0 : 5.0 * std::pow (400.0, static_cast<double> (p.dynRelease));
                    const float cA = static_cast<float> (1.0 - std::exp (-hopSec / (atkMs * 0.001)));
                    const float cR = static_cast<float> (1.0 - std::exp (-hopSec / (relMs * 0.001)));
                    const float range = std::clamp (p.dynRange, -30.0f, 30.0f);
                    float worst = 0.0f;
                    for (int k = 0; k < kSpecBins; ++k)
                    {
                        const float target = range * amt[static_cast<size_t> (k)] * mask[static_cast<size_t> (k)];
                        float& g = gb[k];
                        const bool more = std::abs (target) > std::abs (g);
                        g += (target - g) * (more ? cA : cR);
                        if (std::abs (g) > std::abs (worst)) worst = g;
                        const float gl = lin (g);
                        // 2x2 matrix of this band's real gain, multiplied into the running per-bin matrix.
                        float B00 = 1, B01 = 0, B10 = 0, B11 = 1;
                        if (pm.ms == 1)      { B00 = B11 = 0.5f * (gl + 1.0f); B01 = B10 = 0.5f * (gl - 1.0f); }
                        else if (pm.ms == 2) { B00 = B11 = 0.5f * (1.0f + gl); B01 = B10 = 0.5f * (1.0f - gl); }
                        else
                        {
                            if (pm.mask & 1u) B00 = gl;
                            if (pm.mask & 2u) B11 = gl;
                        }
                        const auto ks = static_cast<size_t> (k);
                        const float a = gLL[ks], bb = gLR[ks], c = gRL[ks], d = gRR[ks];
                        gLL[ks] = B00 * a + B01 * c; gLR[ks] = B00 * bb + B01 * d;
                        gRL[ks] = B10 * a + B11 * c; gRR[ks] = B10 * bb + B11 * d;
                    }
                    bandActivity[b] = worst;
                }

                // Apply the matrices and go back to time.
                for (int k = 0; k < kSpecBins; ++k)
                {
                    const auto ks = static_cast<size_t> (k);
                    const float lr = xl[2 * ks], li = xl[2 * ks + 1], rr = xr[2 * ks], ri = xr[2 * ks + 1];
                    const float yLr = gLL[ks] * lr + gLR[ks] * rr, yLi = gLL[ks] * li + gLR[ks] * ri;
                    const float yRr = gRL[ks] * lr + gRR[ks] * rr, yRi = gRL[ks] * li + gRR[ks] * ri;
                    z[2 * ks]     = yLr - yRi;
                    z[2 * ks + 1] = yLi + yRr;
                    if (k > 0 && k < kSpecN / 2)
                    {
                        z[static_cast<size_t> (2 * (kSpecN - k))]     = yLr + yRi;
                        z[static_cast<size_t> (2 * (kSpecN - k) + 1)] = -yLi + yRr;
                    }
                }
                f.transform (z.data(), true);
                const float scale = 0.5f / static_cast<float> (kSpecN);
                // The frame's first sample is output kSpecN samples after it entered: write from the next output slot.
                for (int j = 0; j < kSpecN; ++j)
                {
                    const auto idx = static_cast<size_t> ((w + j) & (kSpecN - 1));
                    outL[idx] += z[static_cast<size_t> (2 * j)] * window[static_cast<size_t> (j)] * scale;
                    outR[idx] += z[static_cast<size_t> (2 * j + 1)] * window[static_cast<size_t> (j)] * scale;
                }
            }

            double sampleRate = 48000.0;
            std::vector<float> window, ringL, ringR, ringS, outL, outR, z, z2, xl, xr, xs;
            std::vector<float> magL, magR, magM, magS, magA, magSc, lvl, amt, mask, pref, gLL, gLR, gRL, gRR, gain, binDb;
            std::array<BandParams, bandCount> bands {};
            std::array<bool, bandCount> active {};
            int w = 0, cnt = 0;
        };

        // =====================================================================================
        /** One analyzer trace: Hann-windowed FFT of the newest samples, mapped to 128 log points. */
        struct AnalyzerTrace
        {
            std::vector<float> ring;
            std::vector<float> z;
            int w = 0, hopCount = 0;
            std::array<float, spectrumPoints> smooth {};
            std::array<std::atomic<float>, spectrumPoints> out;

            AnalyzerTrace() { for (auto& o : out) o.store (-120.0f); smooth.fill (-120.0f); }
            void prepare()
            {
                ring.assign (8192, 0.0f);
                z.assign (2 * 8192, 0.0f);
                w = 0; hopCount = 0;
                smooth.fill (-120.0f);
            }
            void clearOutput() noexcept { smooth.fill (-120.0f); for (auto& o : out) o.store (-120.0f, std::memory_order_relaxed); }

            void feed (float x, int sizeLog2, float tilt, double sr, bool freeze) noexcept
            {
                ring[static_cast<size_t> (w)] = x;
                w = (w + 1) & 8191;
                const int N = 1 << sizeLog2;
                const int hop = std::max (512, N / 4);
                if (++hopCount >= hop)
                {
                    hopCount = 0;
                    if (! freeze)
                        compute (N, sizeLog2, tilt, sr);
                }
            }

            void compute (int N, int sizeLog2, float tilt, double sr) noexcept
            {
                for (int j = 0; j < N; ++j)
                {
                    const auto idx = static_cast<size_t> ((w - N + j) & 8191);
                    const double win = 0.5 - 0.5 * std::cos (kTwoPi * j / N);
                    z[static_cast<size_t> (2 * j)] = ring[idx] * static_cast<float> (win);
                    z[static_cast<size_t> (2 * j + 1)] = 0.0f;
                }
                sharedFft (sizeLog2).transform (z.data(), false);
                const double binHz = sr / N;
                const float ampNorm = 4.0f / static_cast<float> (N);
                std::array<float, spectrumPoints> pts {};
                const double octHalf = 0.5 * std::log2 (1000.0) / (spectrumPoints - 1);
                for (int i = 0; i < spectrumPoints; ++i)
                {
                    const double f = pointFrequency (i);
                    const int kLo = static_cast<int> (std::ceil (f * std::pow (2.0, -octHalf) / binHz));
                    const int kHi = static_cast<int> (std::floor (f * std::pow (2.0, octHalf) / binHz));
                    auto levelAt = [&] (int k)
                    {
                        k = std::clamp (k, 1, N / 2);
                        return std::hypot (z[static_cast<size_t> (2 * k)], z[static_cast<size_t> (2 * k + 1)]) * ampNorm;
                    };
                    float mag;
                    if (kHi >= kLo)
                    {
                        mag = 0.0f;
                        for (int k = kLo; k <= kHi; ++k) mag = std::max (mag, levelAt (k));
                    }
                    else
                    {
                        const double pos = f / binHz;
                        const int k0 = static_cast<int> (std::floor (pos));
                        const float t = static_cast<float> (pos - k0);
                        mag = levelAt (k0) * (1.0f - t) + levelAt (k0 + 1) * t;
                    }
                    float db = 20.0f * std::log10 (mag + 1.0e-7f);
                    db += tilt * static_cast<float> (std::log2 (f / 1000.0));
                    pts[static_cast<size_t> (i)] = std::clamp (db, -120.0f, 30.0f);
                }
                for (int i = 0; i < spectrumPoints; ++i)
                {
                    auto& s = smooth[static_cast<size_t> (i)];
                    const float v = pts[static_cast<size_t> (i)];
                    s = v > s ? s + (v - s) * 0.6f : s + (v - s) * 0.2f;
                    out[static_cast<size_t> (i)].store (s, std::memory_order_relaxed);
                }
            }
        };
    }

    // =========================================================================================
    // The effect
    namespace
    {
        struct ChanState
        {
            double za[kMaxSec][2] {};
            double zb[kMaxSec][2] {};
            void clear() noexcept { std::memset (za, 0, sizeof za); std::memset (zb, 0, sizeof zb); }
        };

        inline void runCascade (const Cascade& c, double (*z)[2], double* buf, int n) noexcept
        {
            for (int s = 0; s < c.n; ++s)
            {
                const Biq& q = c.s[static_cast<size_t> (s)];
                double z1 = z[s][0], z2 = z[s][1];
                for (int i = 0; i < n; ++i)
                {
                    const double x = buf[i];
                    const double y = q.b0 * x + z1;
                    z1 = q.b1 * x - q.a1 * y + z2;
                    z2 = q.b2 * x - q.a2 * y;
                    buf[i] = y;
                }
                z[s][0] = z1; z[s][1] = z2;
            }
        }

        constexpr int kProcMax = kChunk * kOs;

        /** The band's response on one channel buffer, in place, with the enable ramp w0 -> w1 across the buffer. */
        void runBandChannel (const BandFilter& f, ChanState& st, double* buf, int n, float w0, float w1) noexcept
        {
            std::array<double, kProcMax> a, b;
            std::memcpy (a.data(), buf, sizeof (double) * static_cast<size_t> (n));
            runCascade (f.a, st.za, a.data(), n);
            if (f.t > 0.0f)
            {
                std::memcpy (b.data(), buf, sizeof (double) * static_cast<size_t> (n));
                runCascade (f.b, st.zb, b.data(), n);
                const double t = f.t;
                for (int i = 0; i < n; ++i)
                    a[static_cast<size_t> (i)] = a[static_cast<size_t> (i)] * (1.0 - t) + b[static_cast<size_t> (i)] * t;
            }
            bool bad = false;
            for (int i = 0; i < n; ++i)
            {
                const double y = a[static_cast<size_t> (i)];
                if (! std::isfinite (y)) { bad = true; break; }
            }
            if (bad)
            {
                st.clear();
                return;
            }
            const bool full = w0 >= 1.0f && w1 >= 1.0f;
            for (int i = 0; i < n; ++i)
            {
                const double y = a[static_cast<size_t> (i)];
                if (full)
                    buf[i] = y;
                else
                {
                    const double w = w0 + (static_cast<double> (w1) - w0) * (i + 1.0) / n;
                    buf[i] += w * (y - buf[i]);
                }
            }
        }

        struct BandRt
        {
            BandParams raw;
            bool primed = false;
            double sFreq = 1000.0, sGain = 0.0, sQ = 1.0, sSlope = 12.0;
            double dyn = 0.0;
            BandFilter filt;
            double dFreq = -1.0, dGain = 1.0e9, dQ = -1.0, dSlope = -1.0;   // values the filter was designed for
            int dShape = -1, dPlace = -1, dMode = -1, dKey = -1;
            bool dGainQ = false;
            float w = 0.0f, wPrev = 0.0f;
            std::array<ChanState, kMaxChannels> st {};
            // dynamics detector (base rate)
            Biq d1, d2;
            double dz1[2] {}, dz2[2] {};
            double env = 0.0, avgDb = -60.0;
            double detFreq = -1.0, detQ = -1.0, detLo = -1.0, detHi = -1.0;
            int detShape = -1, detTrig = -1;
            bool dynLive = false;

            void clearStates() noexcept { for (auto& s : st) s.clear(); }
        };

        struct SoloRt
        {
            BandFilter filt;
            std::array<ChanState, kMaxChannels> st {};
            int band = -1;
            BandParams made;
            double sr = 0.0;
            float amount = 0.0f;
        };

        class Worker
        {
        public:
            ~Worker() { stop(); }
            void start()
            {
                if (th.joinable())
                    return;
                quit.store (false);
                th = std::thread ([this]
                {
                    DesignScratch scratch;
                    scratch.ensure (131072);
                    while (! quit.load (std::memory_order_acquire))
                    {
                        const auto r = reqSeq.load (std::memory_order_acquire);
                        if (r != doneSeq.load (std::memory_order_acquire))
                        {
                            DesignResult res;
                            designFir (inputs[r & 1u], scratch, target, res);
                            result = res;
                            doneSeq.store (r, std::memory_order_release);
                        }
                        else
                            std::this_thread::sleep_for (std::chrono::milliseconds (3));
                    }
                });
            }
            void stop()
            {
                if (! th.joinable())
                    return;
                quit.store (true, std::memory_order_release);
                th.join();
                reqSeq.store (0); doneSeq.store (0);
            }
            [[nodiscard]] bool running() const noexcept { return th.joinable(); }
            [[nodiscard]] bool busy() const noexcept { return reqSeq.load (std::memory_order_acquire) != doneSeq.load (std::memory_order_acquire); }
            void request (const DesignInput& in, float* dest) noexcept
            {
                const auto next = reqSeq.load (std::memory_order_relaxed) + 1;
                inputs[next & 1u] = in;
                target = dest;
                reqSeq.store (next, std::memory_order_release);
            }
            void waitIdle()
            {
                for (int i = 0; i < 4000 && busy(); ++i)
                    std::this_thread::sleep_for (std::chrono::milliseconds (1));
            }
            DesignResult result;

        private:
            std::thread th;
            std::atomic<bool> quit { false };
            std::atomic<std::uint32_t> reqSeq { 0 }, doneSeq { 0 };
            DesignInput inputs[2];
            float* target = nullptr;
        };

        struct DcBlock
        {
            double r = 0.9985, x1 = 0.0, y1 = 0.0;
            void prepare (double sr) noexcept { r = std::exp (-kTwoPi * 12.0 / std::max (8000.0, sr)); x1 = y1 = 0.0; }
            float run (float in) noexcept
            {
                const double x = in;
                double y = x - x1 + r * y1;
                if (! std::isfinite (y) || std::abs (y) < 1.0e-20) y = 0.0;
                x1 = x; y1 = y;
                return static_cast<float> (y);
            }
        };

        [[nodiscard]] inline float shapeSubtle (float x) noexcept
        {
            // Gentle program-dependent colour: a touch of 2nd and 3rd harmonic that grows with level.
            const float a = std::fabs (x);
            return x + 0.035f * x * a - 0.05f * x * x * x * (0.4f + 0.6f * std::min (1.0f, a));
        }
        [[nodiscard]] inline float shapeWarm (float x) noexcept
        {
            constexpr float drive = 1.6f, bias = 0.12f;
            static const float off = std::tanh (bias);
            static const float slope = drive * (1.0f - off * off);
            return (std::tanh (drive * x + bias) - off) / slope;
        }

        class Impl;
        struct RegistryEntry { std::uint64_t id = 0; Impl* p = nullptr; std::string label; };
        struct Registry
        {
            std::mutex m;
            std::vector<RegistryEntry> list;
            std::uint64_t next = 1;
        };
        [[nodiscard]] Registry& registry() { static Registry r; return r; }
    }

    namespace
    {
        class Impl final : public Effect
        {
        public:
            explicit Impl (bool listed = true) : Effect (EffectType::mrFabPi), inRegistry (listed)
            {
                for (auto& t : telBand) t.store (0.0f);
                auto& r = registry();
                std::lock_guard<std::mutex> lock (r.m);
                id = r.next++;
                if (inRegistry)
                    r.list.push_back ({ id, this, "Mr. Fab-pi " + std::to_string (id) });
            }
            ~Impl() override
            {
                worker.stop();
                auto& r = registry();
                std::lock_guard<std::mutex> lock (r.m);
                r.list.erase (std::remove_if (r.list.begin(), r.list.end(), [this] (const RegistryEntry& e) { return e.p == this; }), r.list.end());
            }

            // ---- Effect interface ------------------------------------------------------------
            void prepare (double sr, int maximumBlockSize) override
            {
                worker.stop();
                sampleRate = (std::isfinite (sr) && sr > 0.0) ? std::clamp (sr, 8000.0, 384000.0) : 48000.0;
                srAtomic.store (sampleRate);
                (void) maximumBlockSize;
                for (int l = kMinFftLog; l <= kMaxFftLog; ++l) (void) sharedFft (l);
                const int maxLat = linearPhaseLatency (4, sampleRate) + SpectralStage::latency + 64;
                ringCap = 1;
                while (ringCap < maxLat + kChunk + 8) ringCap <<= 1;
                for (int c = 0; c < kMaxChannels; ++c)
                    dryRing[static_cast<size_t> (c)].assign (static_cast<size_t> (c < 2 ? ringCap : 128), 0.0f);
                wetDelay[0].assign (static_cast<size_t> (ringCap), 0.0f);
                wetDelay[1] = wetDelay[0];
                fir.allocate();
                audioScratch.ensure (131072);       // synchronous designs are at most High; the first design at any resolution is synchronous too
                spec.prepare (sampleRate);
                for (auto& a : ana) a.prepare();
                for (auto& d : dc) d.prepare (sampleRate);
                glideOut.prepare (sampleRate, 18.0f); glidePan.prepare (sampleRate, 18.0f);
                rampStep = static_cast<float> (1.0 / std::max (1.0, 0.010 * sampleRate));
                if (fir.ok())
                    worker.start();
                reset();
            }

            void reset() noexcept override
            {
                worker.waitIdle();
                for (auto& b : bands) { b.primed = false; b.w = b.wPrev = 0.0f; b.dyn = 0.0; b.env = 0.0; b.avgDb = -60.0; b.clearStates(); b.dFreq = -1.0; b.dShape = -1; }
                for (auto& o : os) o.clear();
                for (auto& o : osRef) o.clear();
                for (auto& o : osSc) o.clear();
                for (auto& r : dryRing) std::fill (r.begin(), r.end(), 0.0f);
                for (auto& r : wetDelay) std::fill (r.begin(), r.end(), 0.0f);
                dryW = 0;
                chunkPos = 0;
                spec.reset();
                for (auto& d : dc) d.prepare (sampleRate);
                glideOut.reset(); glidePan.reset();
                actRamp = -1.0f; mixRampC.fill (-1.0f); charRamp = 0.0f; settle = 0.0f; soloRt.amount = 0.0f;
                haveConfig = false;
                autoValid = false; makeupDb = 0.0f;
                firPending = false; samplesSinceDesign = 1 << 20;
                reduction.store (0.0f, std::memory_order_relaxed);
                for (auto& t : telBand) t.store (0.0f);
                telPeakL.store (0.0f); telPeakR.store (0.0f); telRmsL.store (0.0f); telRmsR.store (0.0f);
                for (auto& a : ana) a.clearOutput();
            }

            int latencySamples() const noexcept override
            {
                const auto g = readGlobal (*this);
                const int modeLat = modeLatency (g.mode, g.resolution);
                return modeLat + (spectralRequested (g) ? SpectralStage::latency : 0);
            }

            void process (float* left, float* right, int numSamples, const float* scL, const float* scR, double) noexcept override
            {
                float* ch[2] { left, right };
                const float* sc[2] { scL, scR };
                const int nsc = (scL != nullptr && scR != nullptr) ? 2 : (scL != nullptr ? 1 : (scR != nullptr ? 1 : 0));
                if (scL == nullptr && scR != nullptr) sc[0] = scR;
                processInternal (ch, 2, numSamples, sc, nsc, false);
            }

            void processMulti (float* const* ch, int nch, int n, const float* const* sc, int nsc) noexcept
            {
                processInternal (ch, nch, n, sc, nsc, true);
            }

            // ---- state -----------------------------------------------------------------------
            [[nodiscard]] std::string saveState() const override
            {
                std::lock_guard<std::mutex> lock (stateMutex);
                return encodeState (hasRef ? refDb.data() : nullptr, midiState);
            }
            void loadState (std::string_view v) override
            {
                std::lock_guard<std::mutex> lock (stateMutex);
                bool has = false;
                std::string midi;
                std::array<float, spectrumPoints> ref {};
                if (decodeState (v, ref.data(), has, midi))
                {
                    hasRef = has;
                    if (has) refDb = ref;
                    midiState = midi;
                }
                else
                {
                    hasRef = false;
                    midiState.clear();
                }
            }
            void setReference (const float* db, int count)
            {
                std::lock_guard<std::mutex> lock (stateMutex);
                if (db == nullptr || count <= 0) { hasRef = false; return; }
                for (size_t i = 0; i < refDb.size(); ++i)
                {
                    const double pos = static_cast<double> (i) * (count - 1) / (refDb.size() - 1);
                    const int k0 = static_cast<int> (pos), k1 = std::min (count - 1, k0 + 1);
                    const double t = pos - k0;
                    refDb[i] = static_cast<float> (db[k0] * (1.0 - t) + db[k1] * t);
                }
                hasRef = true;
            }
            bool getReference (float* out, int count) const
            {
                std::lock_guard<std::mutex> lock (stateMutex);
                if (! hasRef || out == nullptr) return false;
                for (int i = 0; i < count; ++i)
                    out[i] = refDb[static_cast<size_t> (std::min (i, static_cast<int> (refDb.size()) - 1))];
                return true;
            }
            void setMidi (const std::string& s) { std::lock_guard<std::mutex> lock (stateMutex); midiState = s; }
            std::string midi() const { std::lock_guard<std::mutex> lock (stateMutex); return midiState; }

            Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.peakL = telPeakL.load (std::memory_order_relaxed);
                t.peakR = telPeakR.load (std::memory_order_relaxed);
                t.rmsL = telRmsL.load (std::memory_order_relaxed);
                t.rmsR = telRmsR.load (std::memory_order_relaxed);
                for (size_t i = 0; i < spectrumPoints; ++i)
                {
                    t.preSpectrumDb[i]  = ana[0].out[i].load (std::memory_order_relaxed);
                    t.postSpectrumDb[i] = ana[1].out[i].load (std::memory_order_relaxed);
                    t.scSpectrumDb[i]   = ana[2].out[i].load (std::memory_order_relaxed);
                }
                for (size_t i = 0; i < bandCount; ++i)
                    t.bandDynGainDb[i] = telBand[i].load (std::memory_order_relaxed);
                const auto g = readGlobal (*this);
                t.latencySamples = latencySamples();
                t.dynDisabledByResolution = g.mode == 2 && g.resolution >= 3;
                t.active = g.active;
                t.spectralActive = spectralRequested (g);
                t.autoGainDb = telMakeup.load (std::memory_order_relaxed);
                return t;
            }

            [[nodiscard]] std::uint64_t instanceId() const noexcept { return id; }
            [[nodiscard]] double rate() const noexcept { return srAtomic.load (std::memory_order_relaxed); }

        private:
            // ------------------------------------------------------------------------------------
            [[nodiscard]] int modeLatency (int mode, int res) const noexcept
            {
                if (mode == 0) return 0;
                if (mode == 1) return naturalPhaseLatencySamples;
                return linearPhaseLatency (res, srAtomic.load (std::memory_order_relaxed));
            }
            [[nodiscard]] bool spectralRequested (const GlobalParams& g) const noexcept
            {
                if (g.mode == 2 && g.resolution >= 3)
                    return false;
                for (int b = 0; b < bandCount; ++b)
                {
                    const int base = bandBase (b);
                    if (ichoice (*this, base + bEnabled, 0, 2, 0) != 1 || param (base + bSpectral) < 0.5f)
                        continue;
                    const auto shape = static_cast<Shape> (ichoice (*this, base + bShape, 0, shapeCount - 1, 0));
                    if (spectralCapable (shape))
                        return true;
                }
                return false;
            }

            [[nodiscard]] float dryAt (int c, int delay) const noexcept
            {
                const auto& r = dryRing[static_cast<size_t> (c)];
                const int mask = static_cast<int> (r.size()) - 1;
                return r[static_cast<size_t> ((dryW - delay) & mask)];
            }

            void reconfigure (const GlobalParams& g, int mode, int totalLatency, bool specOn)
            {
                worker.waitIdle();
                firPending = false;
                for (auto& b : bands) { b.clearStates(); b.dFreq = -1.0; b.dShape = -1; b.dMode = -1; b.primed = false; b.dyn = 0.0; }
                for (auto& o : os) o.clear();
                for (auto& o : osRef) o.clear();
                for (auto& r : dryRing) std::fill (r.begin(), r.end(), 0.0f);
                for (auto& r : wetDelay) std::fill (r.begin(), r.end(), 0.0f);
                dryW = 0;
                spec.reset();
                if (mode == 2 && fir.ok())
                    fir.configure (tapsFor (g.resolution));
                samplesSinceDesign = 1 << 20;
                wetW = 0;
                lastDesignValid = false;
                settle = 0.0f;
                curMode = mode; curRes = g.resolution; curLatency = totalLatency; curSpec = specOn;
                haveConfig = true;
            }

            void designDetector (BandRt& b, const BandParams& p) noexcept
            {
                if (b.detShape == static_cast<int> (p.shape) && b.detFreq == p.freq && b.detQ == p.q && b.detLo == p.scLow && b.detHi == p.scHigh && b.detTrig == p.trigger)
                    return;
                b.detShape = static_cast<int> (p.shape); b.detFreq = p.freq; b.detQ = p.q; b.detLo = p.scLow; b.detHi = p.scHigh; b.detTrig = p.trigger;
                b.d1 = Biq {}; b.d2 = Biq {};
                const double sr = sampleRate;
                if (p.trigger == 1)
                {
                    b.d1 = second (1, 0, 0, 1, 1.4142135623731, 1, betaFor (p.scLow, sr));
                    b.d2 = second (0, 0, 1, 1, 1.4142135623731, 1, betaFor (std::min (static_cast<double> (p.scHigh), 0.45 * sr), sr));
                }
                else if (p.shape == Shape::bell)
                    b.d1 = second (0, 1.0 / std::clamp (static_cast<double> (p.q), 0.5, 6.0), 0, 1, 1.0 / std::clamp (static_cast<double> (p.q), 0.5, 6.0), 1, betaFor (p.freq, sr));
                else if (p.shape == Shape::lowShelf)
                    b.d1 = second (0, 0, 1, 1, 1.4142135623731, 1, betaFor (p.freq, sr));
                else if (p.shape == Shape::highShelf)
                    b.d1 = second (1, 0, 0, 1, 1.4142135623731, 1, betaFor (p.freq, sr));
                b.dz1[0] = b.dz1[1] = b.dz2[0] = b.dz2[1] = 0.0;
            }

            // ------------------------------------------------------------------------------------
            void processInternal (float* const* ch, int nch, int n, const float* const* sc, int nsc, bool multi) noexcept
            {
                if (n <= 0 || ch == nullptr)
                    return;
                if (dryRing[0].empty())
                    prepare (48000.0, 512);   // used before prepare(): set up with defaults
                nch = std::clamp (nch, 1, kMaxChannels);
                for (int c = 0; c < nch; ++c)
                    if (ch[c] == nullptr)
                        return;

                const auto g = readGlobal (*this);
                int mode = g.mode;
                if (multi && mode == 2) mode = 1;
                const bool dynOk = ! (mode == 2 && g.resolution >= 3);
                bool specOn = false;
                if (! multi && nch == 2 && dynOk)
                    specOn = spectralRequested (g);
                const int modeLat = mode == 0 ? 0 : (mode == 1 ? naturalPhaseLatencySamples : linearPhaseLatency (g.resolution, sampleRate));
                const int totalLat = modeLat + (specOn ? SpectralStage::latency : 0);
                if (mode == 2 && ! fir.ok())
                    mode = 1;
                if (! haveConfig || mode != curMode || (mode == 2 && g.resolution != curRes) || totalLat != curLatency || specOn != curSpec)
                    reconfigure (g, mode, totalLat, specOn);

                // Chunks are aligned to a running sample count, so the result never depends on the host's block size.
                for (int pos = 0; pos < n;)
                {
                    const int cn = std::min (kChunk - chunkPos, n - pos);
                    chunk (g, mode, specOn, ch, nch, pos, cn, sc, nsc, totalLat, dynOk);
                    pos += cn;
                    chunkPos = (chunkPos + cn) % kChunk;
                }
            }

            void chunk (const GlobalParams& g, int mode, bool specOn, float* const* ch, int nch, int pos, int cn,
                        const float* const* sc, int nsc, int totalLat, bool dynOk) noexcept
            {
                const double chunkSec = cn / sampleRate;
                const bool os4 = mode == 1;
                const int nProc = cn * (os4 ? kOs : 1);
                const double dsr = designRate (mode, sampleRate);

                // ---- input, dry (PDC aligned), external side-chain -------------------------------
                bool haveSc = false;
                for (int i = 0; i < cn; ++i)
                {
                    for (int c = 0; c < nch; ++c)
                    {
                        const float x = sanitize (ch[c][pos + i]);
                        inBuf[static_cast<size_t> (c)][static_cast<size_t> (i)] = x;
                        auto& r = dryRing[static_cast<size_t> (c)];
                        const int mask = static_cast<int> (r.size()) - 1;
                        r[static_cast<size_t> ((dryW + i) & mask)] = x;
                        dryBuf[static_cast<size_t> (c)][static_cast<size_t> (i)] = r[static_cast<size_t> ((dryW + i - totalLat) & mask)];
                    }
                    if (nsc >= 2 && sc[0] != nullptr && sc[1] != nullptr)
                    {
                        scBuf[static_cast<size_t> (i)] = 0.5 * (sanitize (sc[0][pos + i]) + sanitize (sc[1][pos + i]));
                        haveSc = true;
                    }
                    else if (nsc >= 1 && sc[0] != nullptr)
                    {
                        scBuf[static_cast<size_t> (i)] = sanitize (sc[0][pos + i]);
                        haveSc = true;
                    }
                    else
                        scBuf[static_cast<size_t> (i)] = 0.0;
                }
                dryW = (dryW + cn) & (ringCap - 1);
                // (dryW above is masked by the big ring; small rings use their own masks, which divide ringCap.)

                // ---- analyzer: input and side-chain ----------------------------------------------------
                const int anaLog = 10 + g.anaRes;
                for (int i = 0; i < cn; ++i)
                {
                    const float mono = nch >= 2 ? 0.5f * (static_cast<float> (inBuf[0][static_cast<size_t> (i)]) + static_cast<float> (inBuf[1][static_cast<size_t> (i)]))
                                                : static_cast<float> (inBuf[0][static_cast<size_t> (i)]);
                    if (g.anaPre) ana[0].feed (mono, anaLog, g.anaTilt, sampleRate, g.freeze);
                    if (g.anaSc) ana[2].feed (haveSc ? static_cast<float> (scBuf[static_cast<size_t> (i)]) : mono, anaLog, g.anaTilt, sampleRate, g.freeze);
                }
                if (! g.anaPre && anaWasOn[0]) ana[0].clearOutput();
                if (! g.anaSc && anaWasOn[2]) ana[2].clearOutput();
                anaWasOn[0] = g.anaPre; anaWasOn[2] = g.anaSc;

                // ---- bands: parameters, dynamics, smoothing -----------------------------------------------
                const float wStep = static_cast<float> (cn) * rampStep;
                const double smoothA = 1.0 - std::exp (-chunkSec / 0.008);
                const double dynA = 1.0 - std::exp (-chunkSec / 0.004);
                int liveBands = 0;
                bool anyOn = false;
                unsigned touched = 0;
                std::array<BandParams, bandCount> specBands {};
                std::array<bool, bandCount> specFlags {};
                float minDyn = 0.0f;
                for (int b = 0; b < bandCount; ++b)
                {
                    auto& rt = bands[static_cast<size_t> (b)];
                    const BandParams p = readBand (*this, b);
                    rt.raw = p;
                    const bool on = p.isOn();
                    const bool spectralBand = on && p.spectral && spectralCapable (p.shape);
                    specBands[static_cast<size_t> (b)] = p;
                    specFlags[static_cast<size_t> (b)] = spectralBand && specOn;

                    rt.wPrev = rt.w;
                    rt.w = on ? std::min (1.0f, rt.w + wStep) : std::max (0.0f, rt.w - wStep);
                    if (! on && rt.w <= 0.0f && rt.wPrev <= 0.0f)
                    {
                        if (rt.primed) { rt.clearStates(); rt.primed = false; rt.dyn = 0.0; rt.env = 0.0; rt.dFreq = -1.0; rt.dShape = -1; }
                        telBand[static_cast<size_t> (b)].store (0.0f, std::memory_order_relaxed);
                        continue;
                    }
                    ++liveBands;
                    anyOn = anyOn || on;
                    touched |= mapPlacement (p.place, nch).mask;

                    // dynamics (time domain; spectral bands are handled by the STFT stage)
                    const bool dynActive = on && dynOk && dynamicCapable (p.shape) && ! p.spectral && std::abs (p.dynRange) > 0.01f;
                    double dynTarget = 0.0;
                    if (dynActive)
                    {
                        designDetector (rt, p);
                        const auto pm = mapPlacement (p.place, nch);
                        const double atkMs = std::abs (p.dynAttack - 0.5f) < 0.005f ? 10.0 : 0.5 * std::pow (400.0, static_cast<double> (p.dynAttack));
                        const double relMs = std::abs (p.dynRelease - 0.5f) < 0.005f ? 120.0 : 5.0 * std::pow (400.0, static_cast<double> (p.dynRelease));
                        const double cA = 1.0 - std::exp (-1.0 / (atkMs * 0.001 * sampleRate));
                        const double cR = 1.0 - std::exp (-1.0 / (relMs * 0.001 * sampleRate));
                        const bool useSc = p.extSc && haveSc;
                        for (int i = 0; i < cn; ++i)
                        {
                            double x;
                            if (useSc) x = scBuf[static_cast<size_t> (i)];
                            else if (p.place == static_cast<int> (Place::left) && nch >= 2) x = inBuf[0][static_cast<size_t> (i)];
                            else if (p.place == static_cast<int> (Place::right) && nch >= 2) x = inBuf[1][static_cast<size_t> (i)];
                            else if (pm.ms == 1) x = 0.5 * (inBuf[0][static_cast<size_t> (i)] + inBuf[1][static_cast<size_t> (i)]);
                            else if (pm.ms == 2) x = 0.5 * (inBuf[0][static_cast<size_t> (i)] - inBuf[1][static_cast<size_t> (i)]);
                            else
                            {
                                double acc = 0.0; int cnt = 0;
                                for (int c = 0; c < nch; ++c)
                                    if (pm.mask & (1u << c)) { acc += inBuf[static_cast<size_t> (c)][static_cast<size_t> (i)]; ++cnt; }
                                x = cnt > 0 ? acc / cnt : 0.0;
                            }
                            // detector filters (transposed direct form II)
                            double y = rt.d1.b0 * x + rt.dz1[0];
                            rt.dz1[0] = rt.d1.b1 * x - rt.d1.a1 * y + rt.dz1[1];
                            rt.dz1[1] = rt.d1.b2 * x - rt.d1.a2 * y;
                            double y2 = rt.d2.b0 * y + rt.dz2[0];
                            rt.dz2[0] = rt.d2.b1 * y - rt.d2.a1 * y2 + rt.dz2[1];
                            rt.dz2[1] = rt.d2.b2 * y - rt.d2.a2 * y2;
                            if (! std::isfinite (y2)) { y2 = 0.0; rt.dz1[0] = rt.dz1[1] = rt.dz2[0] = rt.dz2[1] = 0.0; }
                            const double pw = y2 * y2;
                            rt.env += (pw > rt.env ? cA : cR) * (pw - rt.env);
                        }
                        if (rt.env < 1.0e-25) rt.env = 0.0;
                        const double level = 10.0 * std::log10 (2.0 * rt.env + 1.0e-12);
                        double thr;
                        if (p.dynThresh > 0.5f)
                        {
                            if (level > -75.0)
                                rt.avgDb += (level - rt.avgDb) * (1.0 - std::exp (-chunkSec / 2.0));
                            thr = rt.avgDb + 1.0;
                        }
                        else
                            thr = p.dynThresh;
                        const double amount = std::clamp ((level - thr) / 6.0, 0.0, 1.0);
                        dynTarget = static_cast<double> (p.dynRange) * amount;
                        rt.dynLive = true;
                    }
                    else
                    {
                        rt.dynLive = false;
                        rt.env = 0.0;
                    }
                    rt.dyn += (dynTarget - rt.dyn) * dynA;
                    if (std::abs (rt.dyn) < 1.0e-4) rt.dyn = 0.0;
                    telBand[static_cast<size_t> (b)].store (static_cast<float> (spectralBand && specOn ? spec.bandActivity[b] : rt.dyn), std::memory_order_relaxed);
                    minDyn = std::min (minDyn, static_cast<float> (rt.dyn));

                    // smoothing of the static values
                    const double tFreq = std::clamp (static_cast<double> (p.freq), kMinFreq, kMaxFreq);
                    const double tGain = std::clamp (staticGainDb (p, g.gainScale) + rt.dyn, -30.0, 30.0);
                    const double tQ = std::clamp (static_cast<double> (p.q), 0.025, 40.0);
                    const double tSlope = static_cast<double> (p.slope);
                    if (! rt.primed)
                    {
                        rt.sFreq = tFreq; rt.sGain = tGain; rt.sQ = tQ; rt.sSlope = tSlope; rt.primed = true;
                    }
                    else
                    {
                        rt.sFreq = std::exp (std::log (rt.sFreq) + (std::log (tFreq) - std::log (rt.sFreq)) * smoothA);
                        rt.sQ = std::exp (std::log (rt.sQ) + (std::log (tQ) - std::log (rt.sQ)) * smoothA);
                        rt.sGain += (tGain - rt.sGain) * smoothA;
                        rt.sSlope += (tSlope - rt.sSlope) * smoothA;
                        if (std::abs (std::log (tFreq / rt.sFreq)) < 1.0e-5) rt.sFreq = tFreq;
                        if (std::abs (std::log (tQ / rt.sQ)) < 1.0e-5) rt.sQ = tQ;
                        if (std::abs (tGain - rt.sGain) < 1.0e-4) rt.sGain = tGain;
                        if (std::abs (tSlope - rt.sSlope) < 1.0e-3) rt.sSlope = tSlope;
                    }
                }
                reduction.store (minDyn, std::memory_order_relaxed);

                // ---- wet signal --------------------------------------------------------------------------
                // wetBuf starts as the (undelayed) input; the engines below delay it by modeLat.
                if (mode == 2)
                    runLinear (g, specOn, cn, nch, dynOk);
                else
                    runBank (g, mode, os4, nProc, cn, nch, dsr);

                if (specOn)
                {
                    spec.setBands (specBands, specFlags, 1.0);
                    for (int i = 0; i < cn; ++i)
                    {
                        scF[0][static_cast<size_t> (i)] = wetBuf[0][static_cast<size_t> (i)];
                        scF[1][static_cast<size_t> (i)] = wetBuf[1][static_cast<size_t> (i)];
                        scF[2][static_cast<size_t> (i)] = static_cast<float> (scBuf[static_cast<size_t> (i)]);
                    }
                    spec.process (scF[0].data(), scF[1].data(), haveSc ? scF[2].data() : nullptr, cn);
                    for (int i = 0; i < cn; ++i)
                    {
                        wetBuf[0][static_cast<size_t> (i)] = scF[0][static_cast<size_t> (i)];
                        wetBuf[1][static_cast<size_t> (i)] = scF[1][static_cast<size_t> (i)];
                    }
                }

                // ---- Auto Gain (static, from the curve) -----------------------------------------------------
                updateAutoGain (g, dsr);

                // ---- output stage ---------------------------------------------------------------------------
                if (specOn) touched |= 3u;
                (void) anyOn;
                const float charTarget = g.character != 0 ? 1.0f : 0.0f;
                const float actTarget = g.active ? 1.0f : 0.0f;
                const float soloTarget = (g.solo >= 0 && bands[static_cast<size_t> (g.solo)].raw.isOn()) ? 1.0f : 0.0f;
                for (int c = 0; c < nch; ++c)
                    if (mixRampC[static_cast<size_t> (c)] < 0.0f)
                        mixRampC[static_cast<size_t> (c)] = mixOf (mode, touched, c);
                if (actRamp < 0.0f) actRamp = actTarget;
                if (soloTarget > 0.0f) prepareSolo (g);

                const bool gainOff = g.outDb <= silenceOutputDb;
                const float gainTarget = gainOff ? 0.0f
                    : static_cast<float> (dbToGain (g.outDb) * (g.autoGain ? dbToGain (makeupDb) : 1.0)) * (g.invert ? -1.0f : 1.0f);
                const double soloGain = dbToGain (g.soloDb);
                const float gainDummy = 0.0f; (void) gainDummy;

                double sumSqL = 0.0, sumSqR = 0.0;
                float pkL = 0.0f, pkR = 0.0f;
                for (int i = 0; i < cn; ++i)
                {
                    for (int c = 0; c < nch; ++c)
                        mixRampC[static_cast<size_t> (c)] = rampTo (mixRampC[static_cast<size_t> (c)], mixOf (mode, touched, c));
                    actRamp = rampTo (actRamp, actTarget);
                    charRamp = rampTo (charRamp, charTarget);
                    soloRt.amount = rampTo (soloRt.amount, soloTarget);
                    settle = std::min (1.0f, settle + rampStep);
                    const float gOut = glideOut.next (gainTarget);
                    const float panV = glidePan.next (g.pan);
                    const auto iz = static_cast<size_t> (i);

                    std::array<float, kMaxChannels> s {}, d {};
                    for (int c = 0; c < nch; ++c)
                    {
                        const float dry = dryBuf[static_cast<size_t> (c)][iz];
                        d[static_cast<size_t> (c)] = dry;
                        float wet = c < 2 ? wetBuf[static_cast<size_t> (c)][iz] : static_cast<float> (procOut[static_cast<size_t> (c)][iz]);
                        float v;
                        const float mixV = mixRampC[static_cast<size_t> (c)];
                        if (mixV >= 1.0f) v = wet;
                        else if (mixV <= 0.0f) v = dry;
                        else v = dry + mixV * (wet - dry);

                        if (charRamp > 0.0f)
                        {
                            const float shaped = g.character == 1 ? shapeSubtle (v) : shapeWarm (v);
                            v += charRamp * dc[static_cast<size_t> (c)].run (shaped - v);
                        }
                        else if (g.character == 0)
                            (void) dc[static_cast<size_t> (c)].run (0.0f);

                        if (soloRt.amount > 0.0f)
                        {
                            float so = static_cast<float> (soloOutput (c, dry) * soloGain);
                            v = v + soloRt.amount * (so - v);
                        }
                        s[static_cast<size_t> (c)] = v;
                    }

                    // output gain, pan, polarity
                    for (int c = 0; c < nch; ++c)
                        s[static_cast<size_t> (c)] *= gOut;
                    if (nch >= 2 && std::abs (panV) > 1.0e-6f)
                    {
                        float& L = s[0]; float& R = s[1];
                        if (g.panMode == 0)
                        {
                            if (panV > 0.0f) L *= 1.0f - panV; else R *= 1.0f + panV;
                        }
                        else
                        {
                            float m = 0.5f * (L + R), sd = 0.5f * (L - R);
                            if (panV > 0.0f) m *= 1.0f - panV; else sd *= 1.0f + panV;
                            L = m + sd; R = m - sd;
                        }
                    }

                    // true bypass (PDC aligned) and settle after a configuration change
                    const float a = actRamp * settle;
                    for (int c = 0; c < nch; ++c)
                    {
                        float out;
                        if (a >= 1.0f) out = s[static_cast<size_t> (c)];
                        else if (a <= 0.0f) out = d[static_cast<size_t> (c)];
                        else out = d[static_cast<size_t> (c)] + a * (s[static_cast<size_t> (c)] - d[static_cast<size_t> (c)]);
                        out = sanitize (out);
                        ch[c][pos + i] = out;
                        if (c == 0) { pkL = std::max (pkL, std::fabs (out)); sumSqL += static_cast<double> (out) * out; }
                        if (c == 1 || (nch == 1 && c == 0)) { pkR = std::max (pkR, std::fabs (out)); sumSqR += static_cast<double> (out) * out; }
                    }
                    if (g.anaPost)
                    {
                        const float mono = nch >= 2 ? 0.5f * (ch[0][pos + i] + ch[1][pos + i]) : ch[0][pos + i];
                        ana[1].feed (mono, anaLog, g.anaTilt, sampleRate, g.freeze);
                    }
                }
                if (! g.anaPost && anaWasOn[1]) ana[1].clearOutput();
                anaWasOn[1] = g.anaPost;

                telPeakL.store (pkL, std::memory_order_relaxed);
                telPeakR.store (nch >= 2 ? pkR : pkL, std::memory_order_relaxed);
                telRmsL.store (static_cast<float> (std::sqrt (sumSqL / cn)), std::memory_order_relaxed);
                telRmsR.store (static_cast<float> (std::sqrt ((nch >= 2 ? sumSqR : sumSqL) / cn)), std::memory_order_relaxed);
                telMakeup.store (g.autoGain ? static_cast<float> (makeupDb) : 0.0f, std::memory_order_relaxed);
            }

            /** 1 where the wet path is used: always for the time-domain modes (they are exact when nothing acts), only on the channels a band touches in linear phase. */
            [[nodiscard]] static float mixOf (int mode, unsigned touched, int c) noexcept
            {
                if (mode != 2) return 1.0f;
                return (touched & (1u << c)) != 0 ? 1.0f : 0.0f;
            }

            [[nodiscard]] float rampTo (float v, float target) const noexcept
            {
                if (v < target) return std::min (target, v + rampStep);
                if (v > target) return std::max (target, v - rampStep);
                return v;
            }

            void updateAutoGain (const GlobalParams& g, double dsr) noexcept
            {
                (void) dsr;
                if (! g.autoGain)
                {
                    makeupDb = 0.0f;
                    autoValid = false;
                    return;
                }
                bool changed = ! autoValid || lastAutoScale != g.gainScale || lastAutoMode != g.mode || lastAutoGainQ != g.gainQ;
                for (int b = 0; b < bandCount && ! changed; ++b)
                    changed = ! (bands[static_cast<size_t> (b)].raw == lastAutoBands[static_cast<size_t> (b)]);
                if (! changed)
                    return;
                autoValid = true; lastAutoScale = g.gainScale; lastAutoMode = g.mode; lastAutoGainQ = g.gainQ;
                for (int b = 0; b < bandCount; ++b)
                    lastAutoBands[static_cast<size_t> (b)] = bands[static_cast<size_t> (b)].raw;
                makeupDb = static_cast<float> (autoGainMakeupDb (*this, sampleRate));
            }

            // ---- zero latency / natural phase ------------------------------------------------------------
            void runBank (const GlobalParams& g, int mode, bool os4, int nProc, int cn, int nch, double dsr) noexcept
            {
                // Fill the processing buffers.
                for (int c = 0; c < nch; ++c)
                {
                    auto& pb = proc[static_cast<size_t> (c)];
                    if (os4)
                    {
                        for (int i = 0; i < cn; ++i)
                        {
                            float up[4];
                            os[static_cast<size_t> (c)].upsample (static_cast<float> (inBuf[static_cast<size_t> (c)][static_cast<size_t> (i)]), up);
                            for (int k = 0; k < 4; ++k)
                            {
                                pb[static_cast<size_t> (4 * i + k)] = up[k];
                                upRef[static_cast<size_t> (c)][static_cast<size_t> (4 * i + k)] = up[k];
                            }
                        }
                    }
                    else
                        for (int i = 0; i < cn; ++i)
                            pb[static_cast<size_t> (i)] = inBuf[static_cast<size_t> (c)][static_cast<size_t> (i)];
                }

                for (int b = 0; b < bandCount; ++b)
                {
                    auto& rt = bands[static_cast<size_t> (b)];
                    if (! rt.primed || (rt.w <= 0.0f && rt.wPrev <= 0.0f))
                        continue;
                    const auto& p = rt.raw;
                    const auto pm = mapPlacement (p.place, nch);
                    if (pm.mask == 0)
                        continue;
                    // (re)design when anything moved
                    if (rt.dFreq != rt.sFreq || rt.dGain != rt.sGain || rt.dQ != rt.sQ || rt.dSlope != rt.sSlope
                        || rt.dShape != static_cast<int> (p.shape) || rt.dMode != mode || rt.dGainQ != g.gainQ)
                    {
                        BandParams dp = p;
                        dp.freq = static_cast<float> (rt.sFreq); dp.q = static_cast<float> (rt.sQ); dp.slope = static_cast<float> (rt.sSlope);
                        const int oldKey = rt.filt.key;
                        const bool hadB = rt.filt.t > 0.0f;
                        designBand (dp, rt.sGain, g.gainQ, dsr, mode == 0, rt.filt);
                        if (rt.dShape != static_cast<int> (p.shape) || rt.dMode != mode)
                            rt.clearStates();
                        else
                        {
                            const int newKey = rt.filt.key;
                            if (newKey == oldKey + 1)
                                for (auto& s : rt.st) { std::memcpy (s.za, s.zb, sizeof s.za); std::memset (s.zb, 0, sizeof s.zb); }
                            else if (newKey == oldKey - 1)
                                for (auto& s : rt.st) { std::memcpy (s.zb, s.za, sizeof s.zb); std::memset (s.za, 0, sizeof s.za); }
                            else if (newKey != oldKey)
                                rt.clearStates();
                            else if (! hadB && rt.filt.t > 0.0f)
                                for (auto& s : rt.st) std::memset (s.zb, 0, sizeof s.zb);
                        }
                        rt.dFreq = rt.sFreq; rt.dGain = rt.sGain; rt.dQ = rt.sQ; rt.dSlope = rt.sSlope;
                        rt.dShape = static_cast<int> (p.shape); rt.dMode = mode; rt.dGainQ = g.gainQ;
                    }
                    if (pm.ms != 0)
                    {
                        auto& p0 = proc[0]; auto& p1 = proc[1];
                        auto& mid = msBuf[0]; auto& side = msBuf[1];
                        for (int i = 0; i < nProc; ++i)
                        {
                            mid[static_cast<size_t> (i)] = 0.5 * (p0[static_cast<size_t> (i)] + p1[static_cast<size_t> (i)]);
                            side[static_cast<size_t> (i)] = 0.5 * (p0[static_cast<size_t> (i)] - p1[static_cast<size_t> (i)]);
                        }
                        if (pm.ms == 1) runBandChannel (rt.filt, rt.st[0], mid.data(), nProc, rt.wPrev, rt.w);
                        else            runBandChannel (rt.filt, rt.st[1], side.data(), nProc, rt.wPrev, rt.w);
                        for (int i = 0; i < nProc; ++i)
                        {
                            p0[static_cast<size_t> (i)] = mid[static_cast<size_t> (i)] + side[static_cast<size_t> (i)];
                            p1[static_cast<size_t> (i)] = mid[static_cast<size_t> (i)] - side[static_cast<size_t> (i)];
                        }
                    }
                    else
                    {
                        for (int c = 0; c < nch; ++c)
                            if (pm.mask & (1u << c))
                                runBandChannel (rt.filt, rt.st[static_cast<size_t> (c)], proc[static_cast<size_t> (c)].data(), nProc, rt.wPrev, rt.w);
                    }
                }

                // back to the host rate
                for (int c = 0; c < nch; ++c)
                {
                    auto& pb = proc[static_cast<size_t> (c)];
                    if (os4)
                    {
                        for (int i = 0; i < cn; ++i)
                        {
                            float in4[4];
                            for (int k = 0; k < 4; ++k) in4[k] = static_cast<float> (pb[static_cast<size_t> (4 * i + k)]);
                            const float y = os[static_cast<size_t> (c)].downsample (in4);
                            // The oversampler's own pass-band ripple cancels: the EQ is applied as a difference to the aligned dry.
                            const float yRef = osRef[static_cast<size_t> (c)].downsample (&upRef[static_cast<size_t> (c)][static_cast<size_t> (4 * i)]);
                            const float v = dryBuf[static_cast<size_t> (c)][static_cast<size_t> (i)] + (y - yRef);
                            if (c < 2) wetBuf[static_cast<size_t> (c)][static_cast<size_t> (i)] = v;
                            else procOut[static_cast<size_t> (c)][static_cast<size_t> (i)] = v;
                        }
                    }
                    else
                    {
                        for (int i = 0; i < cn; ++i)
                        {
                            const float y = static_cast<float> (pb[static_cast<size_t> (i)]);
                            if (c < 2) wetBuf[static_cast<size_t> (c)][static_cast<size_t> (i)] = y;
                            else procOut[static_cast<size_t> (c)][static_cast<size_t> (i)] = y;
                        }
                    }
                }
            }

            // ---- linear phase --------------------------------------------------------------------------------
            void runLinear (const GlobalParams& g, bool specOn, int cn, int nch, bool dynOk) noexcept
            {
                (void) specOn; (void) dynOk; (void) nch;
                const int taps = tapsFor (g.resolution);
                // design scheduling
                DesignInput di;
                di.sr = sampleRate; di.taps = taps; di.gainQ = g.gainQ;
                for (int b = 0; b < bandCount; ++b)
                {
                    const auto& rt = bands[static_cast<size_t> (b)];
                    if (! rt.primed || rt.w <= 0.0f)
                        continue;
                    auto& dst = di.band[static_cast<size_t> (di.count)];
                    dst = rt.raw;
                    dst.freq = static_cast<float> (rt.sFreq); dst.q = static_cast<float> (rt.sQ); dst.slope = static_cast<float> (rt.sSlope);
                    di.gainDb[static_cast<size_t> (di.count)] = rt.sGain * (usesGain (rt.raw.shape) ? rt.w : 1.0);
                    ++di.count;
                }
                samplesSinceDesign += cn;
                if (firPending && ! worker.busy())
                {
                    fir.installStage (worker.result);
                    firPending = false;
                    samplesSinceDesign = 0;
                }
                if (! firPending && (! lastDesignValid || ! sameDesign (di, lastDesign)) && (samplesSinceDesign >= kBlock || ! fir.hasDesign()))
                {
                    lastDesign = di;
                    lastDesignValid = true;
                    if (taps <= 16384 || ! fir.hasDesign() || ! worker.running())
                    {
                        DesignResult res;
                        designFir (di, audioScratch, fir.stageBuffer(), res);
                        fir.installStage (res);
                        samplesSinceDesign = 0;
                    }
                    else
                    {
                        worker.request (di, fir.stageBuffer());
                        firPending = true;
                    }
                }

                for (int i = 0; i < cn; ++i)
                {
                    wetBuf[0][static_cast<size_t> (i)] = static_cast<float> (inBuf[0][static_cast<size_t> (i)]);
                    wetBuf[1][static_cast<size_t> (i)] = static_cast<float> (inBuf[1][static_cast<size_t> (i)]);
                }
                fir.process (wetBuf[0].data(), wetBuf[1].data(), cn);

                // delay the FIR output up to the reported (sample-rate scaled) latency
                const int native = taps / 2 + kBlock;
                const int extra = std::max (0, linearPhaseLatency (g.resolution, sampleRate) - native);
                if (extra > 0)
                {
                    const int mask = ringCap - 1;
                    for (int i = 0; i < cn; ++i)
                    {
                        for (int c = 0; c < 2; ++c)
                        {
                            auto& r = wetDelay[static_cast<size_t> (c)];
                            r[static_cast<size_t> ((wetW + i) & mask)] = wetBuf[static_cast<size_t> (c)][static_cast<size_t> (i)];
                            wetBuf[static_cast<size_t> (c)][static_cast<size_t> (i)] = r[static_cast<size_t> ((wetW + i - extra) & mask)];
                        }
                    }
                    wetW = (wetW + cn) & mask;
                }
            }

            [[nodiscard]] static bool sameDesign (const DesignInput& a, const DesignInput& b) noexcept
            {
                if (a.count != b.count || a.taps != b.taps || a.gainQ != b.gainQ || a.sr != b.sr)
                    return false;
                for (int i = 0; i < a.count; ++i)
                {
                    const auto& x = a.band[static_cast<size_t> (i)];
                    const auto& y = b.band[static_cast<size_t> (i)];
                    if (x.shape != y.shape || x.place != y.place || x.freq != y.freq || x.q != y.q || x.slope != y.slope
                        || std::abs (a.gainDb[static_cast<size_t> (i)] - b.gainDb[static_cast<size_t> (i)]) > 0.005)
                        return false;
                }
                return true;
            }

            // ---- band solo -------------------------------------------------------------------------------------
            void prepareSolo (const GlobalParams& g) noexcept
            {
                const auto& p = bands[static_cast<size_t> (g.solo)].raw;
                if (soloRt.band == g.solo && soloRt.made == p && soloRt.sr == sampleRate)
                    return;
                BandParams sp = p;
                if (p.shape == Shape::lowCut)        sp.shape = Shape::highCut;
                else if (p.shape == Shape::highCut)  sp.shape = Shape::lowCut;
                else { sp.shape = Shape::bandPass; sp.slope = 12.0f; if (p.shape == Shape::tiltShelf || p.shape == Shape::flatTilt || p.shape == Shape::allPass) sp.q = 0.5f; }
                designBand (sp, 0.0, false, sampleRate, true, soloRt.filt);
                if (soloRt.band != g.solo)
                    for (auto& s : soloRt.st) s.clear();
                soloRt.band = g.solo; soloRt.made = p; soloRt.sr = sampleRate;
            }
            double soloOutput (int c, float x) noexcept
            {
                double v = x;
                runCascade (soloRt.filt.a, soloRt.st[static_cast<size_t> (c)].za, &v, 1);
                if (soloRt.filt.t > 0.0f)
                {
                    double w = x;
                    runCascade (soloRt.filt.b, soloRt.st[static_cast<size_t> (c)].zb, &w, 1);
                    v = v * (1.0 - soloRt.filt.t) + w * soloRt.filt.t;
                }
                return std::isfinite (v) ? v : 0.0;
            }

            // ------------------------------------------------------------------------------------------------------
            std::uint64_t id = 0;
            bool inRegistry = true;
            double sampleRate = 48000.0;
            std::atomic<double> srAtomic { 48000.0 };
            float rampStep = 0.01f;

            std::array<BandRt, bandCount> bands {};
            SoloRt soloRt;
            std::array<std::array<double, kChunk>, kMaxChannels> inBuf {};
            std::array<std::array<double, kProcMax>, kMaxChannels> proc {};
            std::array<std::array<double, kProcMax>, 2> msBuf {};
            std::array<std::array<float, kChunk>, kMaxChannels> dryBuf {}, wetBuf {}, procOut {};
            std::array<std::array<float, kChunk>, 3> scF {};
            std::array<double, kChunk> scBuf {};
            std::array<detail::Oversampler4, kMaxChannels> os {}, osRef {};
            std::array<std::array<float, kProcMax>, kMaxChannels> upRef {};
            std::array<float, kMaxChannels> mixRampC {};
            std::array<detail::Oversampler4, 2> osSc {};
            std::array<std::vector<float>, kMaxChannels> dryRing;
            std::array<std::vector<float>, 2> wetDelay;
            int ringCap = 1, dryW = 0, wetW = 0, chunkPos = 0;

            FirRuntime fir;
            DesignScratch audioScratch;
            Worker worker;
            bool firPending = false, lastDesignValid = false;
            DesignInput lastDesign;
            int samplesSinceDesign = 1 << 20;

            SpectralStage spec;
            std::array<AnalyzerTrace, 3> ana;
            std::array<bool, 3> anaWasOn { true, true, false };
            std::array<DcBlock, kMaxChannels> dc {};
            detail::Glide glideOut, glidePan;

            bool haveConfig = false, curSpec = false;
            int curMode = -1, curRes = -1, curLatency = -1;
            float actRamp = -1.0f, charRamp = 0.0f, settle = 0.0f;

            bool autoValid = false, lastAutoGainQ = false;
            float lastAutoScale = 1.0f; int lastAutoMode = 0;
            std::array<BandParams, bandCount> lastAutoBands {};
            float makeupDb = 0.0f;

            std::atomic<float> telPeakL { 0.0f }, telPeakR { 0.0f }, telRmsL { 0.0f }, telRmsR { 0.0f }, telMakeup { 0.0f };
            std::array<std::atomic<float>, bandCount> telBand;

            mutable std::mutex stateMutex;
            std::array<float, spectrumPoints> refDb {};
            bool hasRef = false;
            std::string midiState;

            friend struct ImplAccess;
        };

        [[nodiscard]] Impl* asImpl (const Effect& fx) noexcept
        {
            return fx.type() == EffectType::mrFabPi ? const_cast<Impl*> (static_cast<const Impl*> (&fx)) : nullptr;
        }
    }

    std::string encodeState (const float* referenceDb128, const std::string& midiLearn)
    {
        std::string s = "mrFabPi:1|ref:";
        if (referenceDb128 != nullptr)
        {
            char buf[24];
            for (int i = 0; i < spectrumPoints; ++i)
            {
                std::snprintf (buf, sizeof buf, i == 0 ? "%.2f" : " %.2f", static_cast<double> (referenceDb128[i]));
                s += buf;
            }
        }
        s += "|midi:";
        for (char c : midiLearn)
            s += (c >= 0x20 && c <= 0x7e && c != '|') ? c : ' ';
        s += "|";
        return s;
    }
    bool decodeState (std::string_view v, float* referenceDb128, bool& hasReference, std::string& midiLearn)
    {
        hasReference = false;
        midiLearn.clear();
        if (v.rfind ("mrFabPi:", 0) != 0)
            return false;
        size_t pos = 0;
        while (pos < v.size())
        {
            size_t e = v.find_first_of ("|\n", pos);
            if (e == std::string_view::npos) e = v.size();
            const auto line = v.substr (pos, e - pos);
            pos = e + 1;
            if (line.rfind ("ref:", 0) == 0)
            {
                const std::string body (line.substr (4));
                const char* p = body.c_str();
                int n = 0;
                while (n < spectrumPoints)
                {
                    char* end = nullptr;
                    const double d = std::strtod (p, &end);
                    if (end == p) break;
                    if (referenceDb128 != nullptr) referenceDb128[n] = static_cast<float> (d);
                    ++n;
                    p = end;
                }
                hasReference = n == spectrumPoints;
            }
            else if (line.rfind ("midi:", 0) == 0)
            {
                midiLearn.assign (line.substr (5));
            }
        }
        return true;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<Impl>();
    }
    std::unique_ptr<Effect> createDetached()
    {
        return std::make_unique<Impl> (false);
    }
    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (auto* p = asImpl (fx))
            return p->telemetry();
        return {};
    }
    void processMultichannel (Effect& fx, float* const* channels, int numChannels, int numSamples, const float* const* sidechain, int numSidechain)
    {
        if (auto* p = asImpl (fx))
            p->processMulti (channels, numChannels, numSamples, sidechain, numSidechain);
    }
    bool placementTouchesChannel (int placement, int channel, int numChannels) noexcept
    {
        if (channel < 0 || channel >= numChannels)
            return false;
        const auto m = mapPlacement (placement, numChannels);
        return (m.mask & (1u << channel)) != 0;
    }
    void setReferenceSpectrum (Effect& fx, const float* db, int count) { if (auto* p = asImpl (fx)) p->setReference (db, count); }
    bool getReferenceSpectrum (const Effect& fx, float* dbOut, int count) { auto* p = asImpl (fx); return p != nullptr && p->getReference (dbOut, count); }
    void setMidiLearnState (Effect& fx, const std::string& s) { if (auto* p = asImpl (fx)) p->setMidi (s); }
    std::string midiLearnState (const Effect& fx) { auto* p = asImpl (fx); return p != nullptr ? p->midi() : std::string(); }
    void setInstanceLabel (Effect& fx, const std::string& label)
    {
        auto& r = registry();
        std::lock_guard<std::mutex> lock (r.m);
        for (auto& e : r.list)
            if (e.p == static_cast<const Impl*> (static_cast<const Effect*> (&fx)))
                e.label = label;
    }
    std::uint64_t instanceId (const Effect& fx)
    {
        auto* p = asImpl (fx);
        return p != nullptr ? p->instanceId() : 0;
    }
    std::vector<InstanceInfo> instances()
    {
        std::vector<InstanceInfo> result;
        auto& r = registry();
        std::lock_guard<std::mutex> lock (r.m);
        for (const auto& e : r.list)
        {
            InstanceInfo info;
            info.id = e.id;
            info.label = e.label;
            const auto g = readGlobal (*e.p);
            info.active = g.active;
            const double sr = e.p->rate();
            std::array<double, spectrumPoints> freqs {}, db {};
            for (int i = 0; i < spectrumPoints; ++i)
                freqs[static_cast<size_t> (i)] = pointFrequency (i);
            computeCurveDb (*e.p, freqs.data(), spectrumPoints, sr, db.data(), -1);
            for (int i = 0; i < spectrumPoints; ++i)
                info.curveDb[static_cast<size_t> (i)] = static_cast<float> (db[static_cast<size_t> (i)]);
            for (int b = 0; b < bandCount; ++b)
                if (ichoice (*e.p, bandParam (b, bEnabled), 0, 2, 0) == 1)
                    ++info.bandsInUse;
            info.postSpectrumDb = e.p->telemetry().postSpectrumDb;
            result.push_back (std::move (info));
        }
        return result;
    }

    void computeCurveDb (const Effect& fx, const double* freqsHz, int count, double sampleRate, double* outDb, int placementFilter)
    {
        const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
        const auto g = readGlobal (fx);
        const double dsr = designRate (g.mode, sr);
        for (int i = 0; i < count; ++i)
            outDb[i] = 0.0;
        for (int b = 0; b < bandCount; ++b)
        {
            const auto p = readBand (fx, b);
            if (! p.isOn() || ! placementMatches (p.place, placementFilter))
                continue;
            BandFilter bf;
            designBand (p, staticGainDb (p, g.gainScale), g.gainQ, dsr, g.mode == 0, bf);
            for (int i = 0; i < count; ++i)
                outDb[i] += 20.0 * std::log10 (std::max (1.0e-12, std::abs (filterResponse (bf, freqsHz[i], dsr))));
        }
    }
}
