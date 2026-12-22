#include "MrBossView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace mb = dsp::mrBoss;

    namespace
    {
        constexpr double kPi = std::numbers::pi;
        constexpr double kTwoPi = 2.0 * std::numbers::pi;
        constexpr float kPiF = juce::MathConstants<float>::pi;
        constexpr float kDialSweepHalfDeg = 139.0f;
        constexpr float kDialSweepHalfRad = kDialSweepHalfDeg * kPiF / 180.0f;

        // Runtime Unicode helpers keep every source literal pure ASCII (<= 127).
        [[nodiscard]] juce::String dotChar()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b7)); }
        [[nodiscard]] juce::String timesChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00d7)); }
        [[nodiscard]] juce::String minusChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2212)); }
        [[nodiscard]] juce::String enDashChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2013)); }
        [[nodiscard]] juce::String infChar()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x221e)); }

        struct VoicingSpec
        {
            const char* name;
            const char* tagA;
            const char* tagB;
            double bandHpHz;
            double bandLpHz;
            float gainScale;
            double lowShelfHz;
            double lowShelfDb;
            double peakHz;
            double peakQ;
            double peakDb;
            double highShelfHz;
            double highShelfDb;
        };

        // Mirrors ms::dsp::mrBoss kVoicings 1:1 (read-only display reference; DSP stays untouched).
        constexpr std::array<VoicingSpec, 6> kVoicings {{
            { "EDGY",    "Upper-mid bite",     "Bright presence",  900.0, 6500.0, 1.25f, 160.0, -4.0, 3000.0, 0.80, 4.0, 7000.0,  1.0 },
            { "CRUNCHY", "Punchy mid grit",    "Tight lows",       450.0, 3600.0, 1.35f, 120.0, -3.0, 1500.0, 0.70, 2.0, 6500.0, -3.0 },
            { "BREAKY",  "Dynamic breakup",    "Harmonic push",    350.0, 5500.0, 1.00f, 100.0,  1.5, 4000.0, 0.90, 2.5, 8000.0,  0.5 },
            { "SILKY",   "Smooth mid polish",  "Airy top",         600.0, 5200.0, 0.95f, 300.0,  1.0, 2000.0, 0.60, 1.5, 6500.0,  3.5 },
            { "BASSY",   "Low-mid weight",     "Sub density",      140.0, 1500.0, 1.00f, 120.0,  4.5,  500.0, 0.70, 2.5, 5000.0, -3.5 },
            { "DUSTY",   "Vintage lo-fi mids", "Soft roll-off",    250.0, 3200.0, 1.00f, 100.0, -3.0,  900.0, 0.70, 2.0, 4500.0, -6.0 }
        }};

        struct DialGeometry
        {
            float cx;
            float cy;
            float r;
            int paramIdx;
            const char* name;
        };

        constexpr std::array<DialGeometry, 4> kDialGeoms {{
            { 103.0f, 378.0f, 42.0f, mb::typeIndex,  "Type"  },
            { 285.0f, 378.0f, 48.0f, mb::driveIndex, "Drive" },
            { 468.0f, 378.0f, 42.0f, mb::mixIndex,   "Mix"   },
            { 647.0f, 378.0f, 42.0f, mb::outDbIndex, "Out"   }
        }};

        [[nodiscard]] int clampVoice (int v) noexcept
        {
            return juce::jlimit (0, mb::typeCount - 1, v);
        }

        [[nodiscard]] int clampVoiceFloat (float v) noexcept
        {
            return clampVoice (std::isfinite (v) ? juce::roundToInt (v) : mb::typeSilky);
        }

        [[nodiscard]] juce::String formatBandRange (int voiceIdx)
        {
            const auto& v = kVoicings[static_cast<size_t> (clampVoice (voiceIdx))];
            const double khz = std::round (v.bandLpHz / 100.0) / 10.0;
            return juce::String (juce::roundToInt (v.bandHpHz)) + " Hz" + enDashChar() + juce::String (khz, 1) + " kHz";
        }

        // -----------------------------------------------------------------------------------------
        // Contrast utilities (WCAG 2.2 AA safety across all 14+ Looks)
        [[nodiscard]] double relLum (juce::Colour c) noexcept
        {
            auto lin = [] (float v)
            {
                return v <= 0.04045f ? static_cast<double> (v) / 12.92
                                     : std::pow ((static_cast<double> (v) + 0.055) / 1.055, 2.4);
            };
            return 0.2126 * lin (c.getFloatRed()) + 0.7152 * lin (c.getFloatGreen()) + 0.0722 * lin (c.getFloatBlue());
        }

        [[nodiscard]] double contrastRatio (juce::Colour a, juce::Colour b) noexcept
        {
            const double la = relLum (a) + 0.05;
            const double lb = relLum (b) + 0.05;
            return std::max (la, lb) / std::min (la, lb);
        }

        [[nodiscard]] juce::Colour ensureContrast (juce::Colour fg, juce::Colour bg, double minRatio) noexcept
        {
            if (contrastRatio (fg, bg) >= minRatio)
                return fg;
            return contrastRatio (colour::text, bg) >= contrastRatio (colour::onAccent, bg)
                       ? colour::text
                       : colour::onAccent;
        }

        // -----------------------------------------------------------------------------------------
        // Parameter helpers
        [[nodiscard]] const dsp::ParamSpec* specAt (int idx)
        {
            const auto& sp = mb::specs();
            return (idx >= 0 && static_cast<size_t> (idx) < sp.size()) ? &sp[static_cast<size_t> (idx)] : nullptr;
        }

        [[nodiscard]] float sanitizeParam (int idx, float v)
        {
            const auto* sp = specAt (idx);
            if (sp == nullptr)
                return 0.0f;
            if (! std::isfinite (v))
                v = sp->defaultValue;
            v = juce::jlimit (sp->min, sp->max, v);
            if (idx == mb::typeIndex || idx == mb::oversample4xIndex || idx == mb::activeIndex)
                v = std::round (v);
            else if (idx == mb::outDbIndex)
                v = std::round (v * 100.0f) / 100.0f;
            else
                v = std::round (v * 10000.0f) / 10000.0f;
            if (std::fabs (v) < 1.0e-6f)
                v = 0.0f;
            return v;
        }

        /** Sound parameters only: Active stays independent of presets, Init, Restore, and A/B banks. */
        [[nodiscard]] bool isSoundParam (int idx) noexcept { return idx != mb::activeIndex; }

        [[nodiscard]] std::map<std::string, float> captureParams (const model::Effect& fx)
        {
            std::map<std::string, float> out;
            int idx = 0;
            for (const auto& sp : mb::specs())
            {
                const auto it = fx.params.find (sp.id);
                out[sp.id] = sanitizeParam (idx, it != fx.params.end() ? it->second : sp.defaultValue);
                ++idx;
            }
            return out;
        }

        [[nodiscard]] std::map<std::string, float> defaultSoundMap()
        {
            std::map<std::string, float> out;
            int idx = 0;
            for (const auto& sp : mb::specs())
            {
                if (isSoundParam (idx))
                    out[sp.id] = sp.defaultValue;
                ++idx;
            }
            return out;
        }

        [[nodiscard]] bool soundEqual (const std::map<std::string, float>& a,
                                       const std::map<std::string, float>& b)
        {
            int idx = 0;
            for (const auto& sp : mb::specs())
            {
                if (isSoundParam (idx))
                {
                    const auto ia = a.find (sp.id);
                    const auto ib = b.find (sp.id);
                    const float va = ia != a.end() ? ia->second : sp.defaultValue;
                    const float vb = ib != b.end() ? ib->second : sp.defaultValue;
                    if (std::fabs (va - vb) > 1.0e-3f * std::max (1.0f, std::fabs (vb)))
                        return false;
                }
                ++idx;
            }
            return true;
        }

        // -----------------------------------------------------------------------------------------
        // Exact complex RBJ biquad evaluation (matching src/dsp/src/Biquad.h & MrBoss.cpp)
        struct BiquadCoeffs
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

            [[nodiscard]] std::complex<double> responseAt (double w) const noexcept
            {
                const double c1 = std::cos (w), s1 = std::sin (w);
                const double c2 = std::cos (2.0 * w), s2 = std::sin (2.0 * w);
                const std::complex<double> num (b0 + b1 * c1 + b2 * c2, -b1 * s1 - b2 * s2);
                const std::complex<double> den (1.0 + a1 * c1 + a2 * c2, -a1 * s1 - a2 * s2);
                const double d = std::norm (den);
                return d > 1.0e-18 ? (num / den) : std::complex<double> (1.0, 0.0);
            }
        };

        [[nodiscard]] BiquadCoeffs makeLowShelf (double sr, double freq, double gainDb) noexcept
        {
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = kTwoPi * std::min (freq, 0.45 * sr) / sr;
            const double c = std::cos (w0), s = std::sin (w0);
            const double sA = std::sqrt (2.0 * A) * s;
            const double p = A + 1.0, m = A - 1.0;
            const double a0 = p + m * c + sA;
            return {
                (A * (p - m * c + sA)) / a0,
                (2.0 * A * (m - p * c)) / a0,
                (A * (p - m * c - sA)) / a0,
                (-2.0 * (m + p * c)) / a0,
                (p + m * c - sA) / a0
            };
        }

        [[nodiscard]] BiquadCoeffs makePeak (double sr, double freq, double q, double gainDb) noexcept
        {
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = kTwoPi * std::min (freq, 0.45 * sr) / sr;
            const double c = std::cos (w0), s = std::sin (w0);
            const double alpha = s / (2.0 * std::max (0.1, q));
            const double a0 = 1.0 + alpha / A;
            return {
                (1.0 + alpha * A) / a0,
                (-2.0 * c) / a0,
                (1.0 - alpha * A) / a0,
                (-2.0 * c) / a0,
                (1.0 - alpha / A) / a0
            };
        }

        [[nodiscard]] BiquadCoeffs makeHighShelf (double sr, double freq, double gainDb) noexcept
        {
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = kTwoPi * std::min (freq, 0.45 * sr) / sr;
            const double c = std::cos (w0), s = std::sin (w0);
            const double sA = std::sqrt (2.0 * A) * s;
            const double p = A + 1.0, m = A - 1.0;
            const double a0 = p - m * c + sA;
            return {
                (A * (p + m * c + sA)) / a0,
                (-2.0 * A * (m + p * c)) / a0,
                (A * (p + m * c - sA)) / a0,
                (2.0 * (m - p * c)) / a0,
                (p - m * c - sA) / a0
            };
        }

        // Exact native shaper constants (matching MrBoss.cpp ShaperConsts)
        [[nodiscard]] inline float hardKnee3 (float v) noexcept
        {
            return v / std::cbrt (1.0f + std::fabs (v) * v * v);
        }

        [[nodiscard]] inline float hardKnee4 (float v) noexcept
        {
            const float v2 = v * v;
            return v / std::sqrt (std::sqrt (1.0f + v2 * v2));
        }

        [[nodiscard]] inline float kneeSide (float u, float t, float r) noexcept
        {
            return u <= t ? u : t + r * std::tanh ((u - t) / r);
        }

        struct ShaperConsts
        {
            float edgyB = 0.30f, edgyOff = 0.0f, edgyNorm = 1.0f;
            float silkyB = 0.20f, silkyOff = 0.0f, silkyNorm = 1.0f;
            float bassyB = 0.08f, bassyOff = 0.0f, bassyNorm = 1.0f;
            float dustyB = 0.10f, dustyOff = 0.0f, dustyNorm = 1.0f;

            ShaperConsts()
            {
                const float a3 = std::fabs (edgyB);
                edgyOff = hardKnee3 (edgyB);
                edgyNorm = 1.0f / std::pow (1.0f + a3 * a3 * a3, -4.0f / 3.0f);
                silkyOff = std::tanh (silkyB);
                silkyNorm = 1.0f / (1.0f - silkyOff * silkyOff);
                bassyOff = std::tanh (bassyB);
                bassyNorm = 1.0f / (1.0f - bassyOff * bassyOff);
                const float k = static_cast<float> (kPi * 0.5);
                dustyOff = std::atan (k * dustyB) / k;
                dustyNorm = 1.0f + (k * dustyB) * (k * dustyB);
            }
        };

        [[nodiscard]] const ShaperConsts& shaperConsts() noexcept
        {
            static const ShaperConsts c;
            return c;
        }

        [[nodiscard]] float freqToGraphX (double freqHz) noexcept
        {
            const double f = std::clamp (freqHz, 20.0, 20000.0);
            return static_cast<float> (54.0 + 429.0 * std::log10 (f / 20.0) / 3.0);
        }

        [[nodiscard]] float linearToDb (float lin) noexcept
        {
            return lin > 1.0e-6f ? (20.0f * std::log10 (lin)) : -120.0f;
        }

        [[nodiscard]] juce::String formatMeterDb (float dbVal)
        {
            if (dbVal <= -119.99f)
                return minusChar() + infChar();
            const float v = std::fabs (dbVal) < 0.05f ? 0.0f : dbVal;
            const juce::String prefix = v >= 0.05f ? "+" : "";
            return (prefix + juce::String (v, 1)).replace ("-", minusChar());
        }

        [[nodiscard]] juce::Point<float> polarPoint (float cx, float cy, float radius, float degFromTop) noexcept
        {
            const float rad = degFromTop * kPiF / 180.0f;
            return { cx + radius * std::sin (rad), cy - radius * std::cos (rad) };
        }

        void drawIconSave (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float sc = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const auto t = juce::AffineTransform::scale (sc).translated (box.getCentreX() - 12.0f * sc,
                                                                         box.getCentreY() - 12.0f * sc);
            juce::Path p;
            p.startNewSubPath (5.0f, 3.0f);
            p.lineTo (17.0f, 3.0f);
            p.lineTo (21.0f, 7.0f);
            p.lineTo (21.0f, 19.0f);
            p.quadraticTo (21.0f, 21.0f, 19.0f, 21.0f);
            p.lineTo (5.0f, 21.0f);
            p.quadraticTo (3.0f, 21.0f, 3.0f, 19.0f);
            p.lineTo (3.0f, 5.0f);
            p.quadraticTo (3.0f, 3.0f, 5.0f, 3.0f);
            p.closeSubPath();
            p.startNewSubPath (8.0f, 3.0f);
            p.lineTo (8.0f, 9.0f);
            p.lineTo (16.0f, 9.0f);
            p.lineTo (16.0f, 3.0f);
            p.startNewSubPath (7.0f, 21.0f);
            p.lineTo (7.0f, 13.0f);
            p.lineTo (17.0f, 13.0f);
            p.lineTo (17.0f, 21.0f);
            p.applyTransform (t);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW * sc, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawIconInfoCircle (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float sc = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const auto t = juce::AffineTransform::scale (sc).translated (box.getCentreX() - 12.0f * sc,
                                                                         box.getCentreY() - 12.0f * sc);
            juce::Path p;
            p.addEllipse (3.0f, 3.0f, 18.0f, 18.0f);
            p.startNewSubPath (12.0f, 8.5f);
            p.lineTo (12.0f, 8.6f);
            p.startNewSubPath (11.0f, 12.0f);
            p.lineTo (12.0f, 12.0f);
            p.lineTo (12.0f, 16.0f);
            p.lineTo (13.0f, 16.0f);
            p.applyTransform (t);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW * sc, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawIconListDetails (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float sc = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const auto t = juce::AffineTransform::scale (sc).translated (box.getCentreX() - 12.0f * sc,
                                                                         box.getCentreY() - 12.0f * sc);
            juce::Path p;
            p.addRoundedRectangle (3.0f, 4.0f, 6.0f, 6.0f, 1.0f);
            p.addRoundedRectangle (3.0f, 14.0f, 6.0f, 6.0f, 1.0f);
            p.startNewSubPath (13.0f, 5.0f);  p.lineTo (21.0f, 5.0f);
            p.startNewSubPath (13.0f, 9.0f);  p.lineTo (18.0f, 9.0f);
            p.startNewSubPath (13.0f, 15.0f); p.lineTo (21.0f, 15.0f);
            p.startNewSubPath (13.0f, 19.0f); p.lineTo (18.0f, 19.0f);
            p.applyTransform (t);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW * sc, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawIconChevronDown (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float sc = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const auto t = juce::AffineTransform::scale (sc).translated (box.getCentreX() - 12.0f * sc,
                                                                         box.getCentreY() - 12.0f * sc);
            juce::Path p;
            p.startNewSubPath (6.0f, 9.0f);
            p.lineTo (12.0f, 15.0f);
            p.lineTo (18.0f, 9.0f);
            p.applyTransform (t);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW * sc, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawIconArrowsDiagonal (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float sc = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const auto t = juce::AffineTransform::scale (sc).translated (box.getCentreX() - 12.0f * sc,
                                                                         box.getCentreY() - 12.0f * sc);
            juce::Path p;
            p.startNewSubPath (16.0f, 4.0f); p.lineTo (20.0f, 4.0f); p.lineTo (20.0f, 8.0f);
            p.startNewSubPath (14.0f, 10.0f); p.lineTo (20.0f, 4.0f);
            p.startNewSubPath (8.0f, 20.0f); p.lineTo (4.0f, 20.0f); p.lineTo (4.0f, 16.0f);
            p.startNewSubPath (4.0f, 20.0f); p.lineTo (10.0f, 14.0f);
            p.applyTransform (t);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW * sc, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawIconWaveformBars (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float sc = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const auto t = juce::AffineTransform::scale (sc).translated (box.getCentreX() - 12.0f * sc,
                                                                         box.getCentreY() - 12.0f * sc);
            juce::Path p;
            p.startNewSubPath (4.0f, 10.5f); p.lineTo (4.0f, 13.5f);
            p.startNewSubPath (8.0f, 7.0f);  p.lineTo (8.0f, 17.0f);
            p.startNewSubPath (12.0f, 8.0f); p.lineTo (12.0f, 16.0f);
            p.startNewSubPath (16.0f, 4.0f); p.lineTo (16.0f, 20.0f);
            p.startNewSubPath (20.0f, 10.0f); p.lineTo (20.0f, 14.0f);
            p.applyTransform (t);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW * sc, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Self-contained radix-2 FFT for genuine insert stereo sample tap (UI/test thread only).
        void runRadix2Fft (std::vector<float>& re, std::vector<float>& im) noexcept
        {
            const size_t n = re.size();
            if (n < 2 || (n & (n - 1)) != 0)
                return;
            for (size_t i = 1, j = 0; i < n; ++i)
            {
                size_t bit = n >> 1;
                for (; (j & bit) != 0; bit >>= 1)
                    j ^= bit;
                j ^= bit;
                if (i < j)
                {
                    std::swap (re[i], re[j]);
                    std::swap (im[i], im[j]);
                }
            }
            for (size_t len = 2; len <= n; len <<= 1)
            {
                const double ang = -kTwoPi / static_cast<double> (len);
                const float wlenRe = static_cast<float> (std::cos (ang));
                const float wlenIm = static_cast<float> (std::sin (ang));
                const size_t half = len >> 1;
                for (size_t i = 0; i < n; i += len)
                {
                    float wRe = 1.0f, wIm = 0.0f;
                    for (size_t j = 0; j < half; ++j)
                    {
                        const size_t u = i + j;
                        const size_t v = u + half;
                        const float tRe = re[v] * wRe - im[v] * wIm;
                        const float tIm = re[v] * wIm + im[v] * wRe;
                        re[v] = re[u] - tRe;
                        im[v] = im[u] - tIm;
                        re[u] += tRe;
                        im[u] += tIm;
                        const float nextWRe = wRe * wlenRe - wIm * wlenIm;
                        wIm = wRe * wlenIm + wIm * wlenRe;
                        wRe = nextWRe;
                    }
                }
            }
        }

        /** Standalone scrollable guide component (used by both HelpOverlay and createHelpContent). */
        struct GuidePage final : public juce::Component
        {
            explicit GuidePage (const model::guides::Guide& g) : guide (g) { setOpaque (true); }

            int layoutFor (int width)
            {
                blocks.clear();
                const float w = static_cast<float> (std::max (200, width)) - 2.0f * pad;
                float y = pad;
                auto addBlock = [&] (const juce::String& text, const juce::Font& f, juce::Colour c, float gap)
                {
                    juce::AttributedString a;
                    a.setWordWrap (juce::AttributedString::byWord);
                    a.append (text, f, c);
                    juce::TextLayout l;
                    l.createLayout (a, w);
                    const float h = l.getHeight();
                    blocks.push_back ({ std::move (l), y });
                    y += h + gap;
                };
                addBlock (juce::String::fromUTF8 (guide.title.c_str()), font (16.5f, Weight::semibold), colour::text, 6.0f);
                addBlock (juce::String::fromUTF8 (guide.summary.c_str()), font (12.0f), colour::textDim, 14.0f);
                int stepNum = 1;
                for (const auto& st : guide.steps)
                {
                    addBlock (juce::String (stepNum++) + ". " + juce::String::fromUTF8 (st.title.c_str()),
                              font (13.0f, Weight::semibold), colour::text, 3.0f);
                    addBlock (juce::String::fromUTF8 (st.body.c_str()),
                              font (12.0f), colour::textDim, st.hint.empty() ? 14.0f : 4.0f);
                    if (! st.hint.empty())
                        addBlock ("Tip: " + juce::String::fromUTF8 (st.hint.c_str()),
                                  font (11.0f, Weight::medium), colour::textDim, 14.0f);
                }
                return juce::roundToInt (y + pad);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                for (const auto& b : blocks)
                    b.layout.draw (g, juce::Rectangle<float> (pad, b.y,
                                                              static_cast<float> (getWidth()) - 2.0f * pad,
                                                              b.layout.getHeight()));
            }

            struct Block { juce::TextLayout layout; float y; };
            static constexpr float pad = 16.0f;
            const model::guides::Guide& guide;
            std::vector<Block> blocks;
        };

        struct StandaloneHelpContent final : public juce::Component
        {
            explicit StandaloneHelpContent (const model::guides::Guide& g) : page (g)
            {
                viewport.setViewedComponent (&page, false);
                viewport.setScrollBarsShown (true, false);
                viewport.setWantsKeyboardFocus (true);
                addAndMakeVisible (viewport);
            }
            ~StandaloneHelpContent() override { viewport.setViewedComponent (nullptr, false); }

            void resized() override
            {
                viewport.setBounds (getLocalBounds());
                const int w = std::max (200, viewport.getMaximumVisibleWidth());
                page.setSize (w, page.layoutFor (w));
            }

            void lookAndFeelChanged() override
            {
                const int w = std::max (200, viewport.getMaximumVisibleWidth());
                page.setSize (w, page.layoutFor (w));
                repaint();
            }

            GuidePage page;
            juce::Viewport viewport;
        };
    }

    // =============================================================================================
    // Static DSP display math & formatting helpers
    // =============================================================================================
    double MrBossView::voiceBandLowHz (int voiceIndex) noexcept
    {
        return kVoicings[static_cast<size_t> (clampVoice (voiceIndex))].bandHpHz;
    }

    double MrBossView::voiceBandHighHz (int voiceIndex) noexcept
    {
        return kVoicings[static_cast<size_t> (clampVoice (voiceIndex))].bandLpHz;
    }

    double MrBossView::voiceBellHz (int voiceIndex) noexcept
    {
        return kVoicings[static_cast<size_t> (clampVoice (voiceIndex))].peakHz;
    }

    double MrBossView::computeToneResponseDb (int voiceIndex,
                                              float drive,
                                              bool oversample4x,
                                              double freqHz,
                                              double hostSr) noexcept
    {
        const auto& v = kVoicings[static_cast<size_t> (clampVoice (voiceIndex))];
        const double d = std::clamp (std::isfinite (drive) ? static_cast<double> (drive) : 0.0, 0.0, 1.0);
        const double a = 1.0 - (1.0 - d) * (1.0 - d);
        if (a <= 1.0e-9)
            return 0.0;

        const double baseSr = (std::isfinite (hostSr) && hostSr > 0.0) ? std::max (8000.0, hostSr) : 48000.0;
        const double effSr = baseSr * (oversample4x ? 4.0 : 1.0);
        const double f = std::clamp (freqHz, 5.0, effSr * 0.49);
        const double w = kTwoPi * f / effSr;

        const auto hLow = makeLowShelf (effSr, v.lowShelfHz, v.lowShelfDb).responseAt (w);
        const auto hPk  = makePeak (effSr, v.peakHz, v.peakQ, v.peakDb).responseAt (w);
        const auto hHi  = makeHighShelf (effSr, v.highShelfHz, v.highShelfDb).responseAt (w);
        const auto hChain = hLow * hPk * hHi;
        const std::complex<double> hTotal = (1.0 - a) + a * hChain;
        const double mag = std::abs (hTotal);
        return mag > 1.0e-6 ? (20.0 * std::log10 (mag)) : -120.0;
    }

    float MrBossView::evaluateShaper (int voiceIndex, float drive, float b) noexcept
    {
        const int vIdx = clampVoice (voiceIndex);
        const float d = std::clamp (std::isfinite (drive) ? drive : 0.0f, 0.0f, 1.0f);
        if (d <= 1.0e-6f)
            return b;

        const auto& v = kVoicings[static_cast<size_t> (vIdx)];
        const auto& c = shaperConsts();
        const float amt = std::min (1.0f, d * 6.0f);
        const float g = (vIdx == mb::typeBreaky)
                            ? (1.0f + 1.2f * d)
                            : (v.gainScale * (1.0f + 7.0f * std::pow (d, 1.4f)));
        const float tp = 0.50f - 0.38f * d;
        const float tn = 0.72f - 0.40f * d;
        const float u = b * g;
        float s = 0.0f;
        switch (vIdx)
        {
            case mb::typeEdgy:
                s = (hardKnee3 (u + c.edgyB) - c.edgyOff) * c.edgyNorm;
                break;
            case mb::typeCrunchy:
                s = hardKnee4 (u);
                break;
            case mb::typeBreaky:
                s = u >= 0.0f ? kneeSide (u, tp, 0.35f) : -kneeSide (-u, tn, 0.50f);
                break;
            case mb::typeSilky:
                s = (std::tanh (u + c.silkyB) - c.silkyOff) * c.silkyNorm;
                break;
            case mb::typeBassy:
                s = (std::tanh (u + c.bassyB) - c.bassyOff) * c.bassyNorm;
                break;
            default:
            {
                const float k = static_cast<float> (kPi * 0.5);
                s = (std::atan (k * (u + c.dustyB)) / k - c.dustyOff) * c.dustyNorm;
                break;
            }
        }
        return b + amt * (s / g - b);
    }

    std::array<float, 10> MrBossView::computeHarmonicLevelsDb (int voiceIndex, float drive) noexcept
    {
        constexpr int kSamples = 256;
        std::array<double, kSamples> wave {};
        for (int k = 0; k < kSamples; ++k)
        {
            const float in = 0.7f * static_cast<float> (std::sin (kTwoPi * static_cast<double> (k) / static_cast<double> (kSamples)));
            wave[static_cast<size_t> (k)] = static_cast<double> (evaluateShaper (voiceIndex, drive, in));
        }

        std::array<double, 10> mags {};
        for (int h = 1; h <= 10; ++h)
        {
            double re = 0.0, im = 0.0;
            for (int k = 0; k < kSamples; ++k)
            {
                const double w = kTwoPi * static_cast<double> (k * h) / static_cast<double> (kSamples);
                re += wave[static_cast<size_t> (k)] * std::cos (w);
                im += wave[static_cast<size_t> (k)] * std::sin (w);
            }
            mags[static_cast<size_t> (h - 1)] = std::hypot (re, im);
        }

        std::array<float, 10> out {};
        if (mags[0] <= 1.0e-9)
        {
            out.fill (-60.0f);
            return out;
        }
        for (size_t i = 0; i < 10u; ++i)
        {
            const double ratio = mags[i] / mags[0];
            const double dbVal = ratio > 1.0e-6 ? (20.0 * std::log10 (ratio)) : -60.0;
            out[i] = static_cast<float> (std::clamp (dbVal, -60.0, 0.0));
        }
        return out;
    }

    juce::String MrBossView::formatParamValue (int paramIndex, float value)
    {
        switch (paramIndex)
        {
            case mb::typeIndex:
                return juce::String (kVoicings[static_cast<size_t> (clampVoiceFloat (value))].name);
            case mb::driveIndex:
            case mb::mixIndex:
                return juce::String (juce::roundToInt (std::clamp (value, 0.0f, 1.0f) * 100.0f)) + "%";
            case mb::outDbIndex:
            {
                float r = std::round (std::clamp (value, -15.0f, 15.0f) * 10.0f) / 10.0f;
                if (std::fabs (r) < 0.05f)
                    r = 0.0f;
                return (juce::String (r > 0.0f ? "+" : "") + juce::String (r, 1) + " dB").replace ("-", minusChar());
            }
            case mb::oversample4xIndex:
                return value >= 0.5f ? ("4" + timesChar() + " oversampling") : ("1" + timesChar() + " direct");
            case mb::activeIndex:
                return value >= 0.5f ? "Active" : "Bypass";
            default:
                return {};
        }
    }

    std::optional<float> MrBossView::parseParamInput (int paramIndex, const juce::String& raw)
    {
        juce::String t = raw.trim().replace (minusChar(), "-");
        if (t.isEmpty())
            return std::nullopt;

        if (paramIndex == mb::typeIndex)
        {
            const auto up = t.toUpperCase();
            for (int i = 0; i < mb::typeCount; ++i)
            {
                if (up == kVoicings[static_cast<size_t> (i)].name || up == juce::String (i))
                    return static_cast<float> (i);
            }
            return std::nullopt;
        }
        if (paramIndex == mb::oversample4xIndex)
        {
            const auto low = t.toLowerCase();
            if (low.startsWith ("4") || low == "on" || low == "true")
                return 1.0f;
            if (low.startsWith ("1") || low == "off" || low == "false" || low == "0" || low == "direct")
                return 0.0f;
            return std::nullopt;
        }
        if (paramIndex == mb::activeIndex)
        {
            const auto low = t.toLowerCase();
            if (low == "active" || low == "on" || low == "1" || low == "true")
                return 1.0f;
            if (low == "bypass" || low == "bypassed" || low == "off" || low == "0" || low == "false")
                return 0.0f;
            return std::nullopt;
        }

        // Strip trailing units (% / dB)
        juce::String cleaned = t.toLowerCase().replace ("db", "").replace ("%", "").trim();
        if (cleaned.isEmpty())
            return std::nullopt;

        const char* start = cleaned.toRawUTF8();
        char* endPtr = nullptr;
        const double parsed = std::strtod (start, &endPtr);
        if (endPtr == start || ! std::isfinite (parsed))
            return std::nullopt;

        if (paramIndex == mb::driveIndex || paramIndex == mb::mixIndex)
        {
            const double scaled = (std::fabs (parsed) <= 1.0 && ! t.contains ("%")) ? parsed : (parsed / 100.0);
            return sanitizeParam (paramIndex, static_cast<float> (scaled));
        }
        if (paramIndex == mb::outDbIndex)
            return sanitizeParam (paramIndex, static_cast<float> (parsed));

        return std::nullopt;
    }

    // =============================================================================================
    // Child component definitions
    // =============================================================================================
    struct MrBossView::HitButton final : public juce::Component, public juce::SettableTooltipClient
    {
        HitButton (MrBossView& o, const juce::String& accessibleName, const juce::String& tip, float rad = 7.0f)
            : owner (o), radius (rad)
        {
            setWantsKeyboardFocus (true);
            setTitle (accessibleName);
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setToggle (bool on)
        {
            if (toggled != on)
            {
                toggled = on;
                setDescription (on ? "Selected" : "");
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::min (radius * owner.map.s, std::min (b.getWidth(), b.getHeight()) * 0.45f);
            if (hovering && isEnabled())
            {
                g.setColour (colour::accent.withAlpha (0.10f));
                g.fillRoundedRectangle (b, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (b.reduced (0.5f), rad, std::max (1.5f, 1.8f * owner.map.s));
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (isEnabled() && ! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()) && onClick)
                onClick();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (isEnabled() && (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey) && onClick)
            {
                onClick();
                return true;
            }
            return false;
        }

        MrBossView& owner;
        float radius = 7.0f;
        bool hovering = false;
        bool toggled = false;
        std::function<void()> onClick;
    };

    // ---------------------------------------------------------------------------------------------
    struct MrBossView::VoiceCard final : public juce::Component, public juce::SettableTooltipClient
    {
        VoiceCard (MrBossView& o, int idx) : owner (o), voiceIdx (idx)
        {
            const auto& v = kVoicings[static_cast<size_t> (voiceIdx)];
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (juce::String (v.name) + " (" + formatBandRange (voiceIdx) + ")");
            setTooltip (juce::String (v.name) + " " + dotChar() + " " + v.tagA + " " + dotChar() + " " + v.tagB
                        + " (" + formatBandRange (voiceIdx) + "). Click to switch voice without changing Drive, Mix, or Out.");
        }

        void setSelected (bool on)
        {
            if (selected != on)
            {
                selected = on;
                setDescription (on ? "Selected" : "");
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const int w = getWidth();
            const int h = getHeight();
            if (w <= 0 || h <= 0)
                return;

            const float dpi = std::clamp (g.getInternalContext().getPhysicalPixelScaleFactor(), 1.0f, 3.0f);
            const int imgW = std::max (1, juce::roundToInt (static_cast<float> (w) * dpi));
            const int imgH = std::max (1, juce::roundToInt (static_cast<float> (h) * dpi));
            const bool focused = hasKeyboardFocus (false);

            const auto bg = selected ? colour::accent
                                     : (hovering ? colour::controlHover : colour::control);
            const auto border = selected ? colour::accent : owner.strokeCol();
            const auto titleInk = selected ? owner.onAccentInk() : colour::text;
            const auto subInk = selected ? owner.onAccentInk() : colour::textDim;
            const auto curveInk = selected ? owner.onAccentInk() : owner.activeAccentCol();

            CacheKey key;
            key.imgW = imgW;
            key.imgH = imgH;
            key.scaleThousandths = juce::roundToInt (owner.map.s * 1000.0f);
            key.selected = selected;
            key.hovering = hovering;
            key.focused = focused;
            key.bg = bg.getARGB();
            key.border = border.getARGB();
            key.titleInk = titleInk.getARGB();
            key.subInk = subInk.getARGB();
            key.curveInk = curveInk.getARGB();

            if (! cacheImage.isValid() || cacheKey != key)
            {
                cacheKey = key;
                cacheImage = juce::Image (juce::Image::ARGB, imgW, imgH, true);
                juce::Graphics cg (cacheImage);
                cg.addTransform (juce::AffineTransform::scale (dpi));
                paintCardContents (cg, bg, border, titleInk, subInk, curveInk, focused);
            }

            g.drawImage (cacheImage, getLocalBounds().toFloat());
        }

        void paintCardContents (juce::Graphics& g,
                                juce::Colour bg,
                                juce::Colour border,
                                juce::Colour titleInk,
                                juce::Colour subInk,
                                juce::Colour curveInk,
                                bool focused) const
        {
            const float s = owner.map.s;
            const auto b = getLocalBounds().toFloat();
            const float rad = std::clamp (8.0f * s, 4.0f, 16.0f);
            const auto& v = kVoicings[static_cast<size_t> (voiceIdx)];
            const bool compact = owner.isCompact();

            g.setColour (bg);
            g.fillRoundedRectangle (b.reduced (0.5f), rad);
            g.setColour (border);
            g.drawRoundedRectangle (b.reduced (0.5f), rad, std::max (0.8f, 1.0f * s));

            if (focused)
            {
                g.setColour (selected ? titleInk : colour::accent);
                g.drawRoundedRectangle (b.reduced (2.0f), std::max (2.0f, rad - 1.5f), std::max (1.5f, 1.8f * s));
            }

            // Miniature saturation curve (x=11..43, y_mid=28 on 151x55 card)
            const float mx1 = b.getX() + 11.0f * owner.map.sx;
            const float mxW = 32.0f * owner.map.sx;
            const float myMid = b.getY() + 28.0f * owner.map.sy;
            const float myAmp = 12.0f * owner.map.sy;

            g.setColour (titleInk.withAlpha (0.24f));
            g.drawLine (mx1, myMid, mx1 + mxW, myMid, std::max (0.8f, 1.0f * s));

            const float endNeg = std::fabs (MrBossView::evaluateShaper (voiceIdx, 0.52f, -1.0f));
            const float endPos = std::fabs (MrBossView::evaluateShaper (voiceIdx, 0.52f, 1.0f));
            const float norm = 1.0f / std::max (1.0e-5f, std::max (endNeg, endPos));

            juce::Path curve;
            constexpr int steps = 38;
            for (int k = 0; k <= steps; ++k)
            {
                const float u = static_cast<float> (k) / static_cast<float> (steps);
                const float xPt = mx1 + mxW * u;
                const float yVal = MrBossView::evaluateShaper (voiceIdx, 0.52f, u * 2.0f - 1.0f) * norm;
                const float yPt = myMid - myAmp * yVal;
                if (k == 0)
                    curve.startNewSubPath (xPt, yPt);
                else
                    curve.lineTo (xPt, yPt);
            }
            g.setColour (curveInk);
            g.strokePath (curve, juce::PathStrokeType (std::max (1.1f, 1.85f * s),
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));

            // Name & band range text (x=52..146 on 151x55 card)
            const float tx = b.getX() + 52.0f * owner.map.sx;
            const float tw = std::max (16.0f, b.getRight() - tx - 5.0f * owner.map.sx);

            g.setColour (titleInk);
            g.setFont (font (std::clamp ((compact ? 14.2f : 13.5f) * s, 8.5f, 27.0f), Weight::semibold));
            g.drawFittedText (v.name,
                              juce::Rectangle<int> (juce::roundToInt (tx),
                                                    juce::roundToInt (b.getY() + 8.0f * owner.map.sy),
                                                    juce::roundToInt (tw),
                                                    std::max (10, juce::roundToInt (20.0f * owner.map.sy))),
                              juce::Justification::centredLeft, 1, 0.78f);

            g.setColour (subInk);
            g.setFont (font (std::clamp ((compact ? 11.4f : 11.0f) * s, 7.5f, 22.0f), Weight::medium));
            g.drawFittedText (formatBandRange (voiceIdx),
                              juce::Rectangle<int> (juce::roundToInt (tx),
                                                    juce::roundToInt (b.getY() + 28.0f * owner.map.sy),
                                                    juce::roundToInt (tw),
                                                    std::max (10, juce::roundToInt (18.0f * owner.map.sy))),
                              juce::Justification::centredLeft, 1, 0.72f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()))
            {
                grabKeyboardFocus();
                owner.selectVoice (voiceIdx);
            }
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.selectVoice (voiceIdx);
                return true;
            }
            if (k == juce::KeyPress::leftKey)
            {
                const int prev = (voiceIdx + mb::typeCount - 1) % mb::typeCount;
                owner.selectVoice (prev);
                if (owner.voiceCards[static_cast<size_t> (prev)] != nullptr)
                    owner.voiceCards[static_cast<size_t> (prev)]->grabKeyboardFocus();
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                const int next = (voiceIdx + 1) % mb::typeCount;
                owner.selectVoice (next);
                if (owner.voiceCards[static_cast<size_t> (next)] != nullptr)
                    owner.voiceCards[static_cast<size_t> (next)]->grabKeyboardFocus();
                return true;
            }
            return false;
        }

        struct CacheKey
        {
            int imgW = 0, imgH = 0, scaleThousandths = 0;
            bool selected = false, hovering = false, focused = false;
            juce::uint32 bg = 0, border = 0, titleInk = 0, subInk = 0, curveInk = 0;
            bool operator== (const CacheKey&) const = default;
        };

        MrBossView& owner;
        int voiceIdx = 0;
        bool selected = false;
        bool hovering = false;
        mutable CacheKey cacheKey;
        mutable juce::Image cacheImage;
    };

    // ---------------------------------------------------------------------------------------------
    struct MrBossView::DialControl final : public juce::Component, public juce::SettableTooltipClient
    {
        DialControl (MrBossView& o, int slotIdx) : owner (o), slot (slotIdx)
        {
            const auto& dg = kDialGeoms[static_cast<size_t> (slot)];
            paramIdx = dg.paramIdx;
            if (const auto* sp = specAt (paramIdx))
            {
                lo = sp->min;
                hi = sp->max;
                def = sp->defaultValue;
            }
            stepped = (paramIdx == mb::typeIndex);
            bipolar = (paramIdx == mb::outDbIndex);
            big = (paramIdx == mb::driveIndex);
            step = stepped ? 1.0f : (bipolar ? 0.1f : 0.01f);
            fineStep = stepped ? 1.0f : (bipolar ? 0.01f : 0.001f);
            value = def;

            setWantsKeyboardFocus (true);
            setTitle (dg.name);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            updateAccessibleText();
        }

        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        void setValue (float v, bool notify)
        {
            v = quantise (juce::jlimit (lo, hi, std::isfinite (v) ? v : def));
            const bool changed = std::fabs (v - value) >= 1.0e-6f;
            if (! changed && ! notify)
                return;
            value = v;
            updateAccessibleText();
            repaint();
            if (notify && changed)
                owner.setParam (paramIdx, v, false);
        }

        void paint (juce::Graphics& g) override
        {
            const int w = getWidth();
            const int h = getHeight();
            if (w <= 0 || h <= 0)
                return;

            const float dpi = std::clamp (g.getInternalContext().getPhysicalPixelScaleFactor(), 1.0f, 3.0f);
            const int imgW = std::max (1, juce::roundToInt (static_cast<float> (w) * dpi));
            const int imgH = std::max (1, juce::roundToInt (static_cast<float> (h) * dpi));
            const bool focused = hasKeyboardFocus (false);
            const bool dark = currentLook().dark;

            const auto col = (paramIdx == mb::mixIndex)   ? owner.cyanCol()
                           : (paramIdx == mb::outDbIndex) ? owner.goldCol()
                                                          : owner.activeAccentCol();

            CacheKey key;
            key.imgW = imgW;
            key.imgH = imgH;
            key.scaleThousandths = juce::roundToInt (owner.map.s * 1000.0f);
            key.valueMilli = juce::roundToInt (value * 1000.0f);
            key.bypassed = owner.bypassed;
            key.hovering = hovering;
            key.focused = focused;
            key.dark = dark;
            key.col = col.getARGB();
            key.dialBase = colour::controlHover.getARGB();
            key.shade = colour::canvas.getARGB();
            key.text = colour::text.getARGB();
            key.textDim = colour::textDim.getARGB();
            key.accent = colour::accent.getARGB();

            if (! cacheImage.isValid() || cacheKey != key)
            {
                cacheKey = key;
                cacheImage = juce::Image (juce::Image::ARGB, imgW, imgH, true);
                juce::Graphics cg (cacheImage);
                cg.addTransform (juce::AffineTransform::scale (dpi));
                paintDialContents (cg, col, dark, focused);
            }

            g.drawImage (cacheImage, getLocalBounds().toFloat());
        }

        void paintDialContents (juce::Graphics& g, juce::Colour col, bool dark, bool focused) const
        {
            const float s = owner.map.s;
            const auto b = getLocalBounds().toFloat();
            const float cx = b.getCentreX();
            const float cy = b.getCentreY();
            const float r = kDialGeoms[static_cast<size_t> (slot)].r * s;
            const bool compact = owner.isCompact();

            const float norm = hi > lo ? juce::jlimit (0.0f, 1.0f, (value - lo) / (hi - lo)) : 0.0f;
            const float angleDeg = -kDialSweepHalfDeg + 2.0f * kDialSweepHalfDeg * norm;
            const float zeroDeg = bipolar ? 0.0f : -kDialSweepHalfDeg;
            const float angleRad = angleDeg * kPiF / 180.0f;
            const float zeroRad = zeroDeg * kPiF / 180.0f;

            const auto dialBase = colour::controlHover;
            const auto shadeCol = colour::canvas;
            const auto hair = owner.hairlineCol();
            const auto stroke = owner.strokeCol();

            // 1. Soft drop shadow beneath dial
            {
                const float sr = r + 11.0f * s;
                juce::ColourGradient sg (shadeCol.withAlpha (dark ? 0.78f : 0.25f), cx, cy + 5.0f * s,
                                         shadeCol.withAlpha (0.0f), cx + sr, cy + 5.0f * s, true);
                g.setGradientFill (sg);
                g.fillEllipse (cx - sr, cy + 5.0f * s - sr, sr * 2.0f, sr * 2.0f);
            }

            // 2. Recessed dark well ring
            g.setColour (shadeCol);
            g.fillEllipse (cx - (r + 2.0f * s), cy - (r + 2.0f * s), (r + 2.0f * s) * 2.0f, (r + 2.0f * s) * 2.0f);

            // 3. Radial graduation ticks
            const int ticks = stepped ? 5 : (big ? 50 : 30);
            for (int j = 0; j <= ticks; ++j)
            {
                const bool major = stepped || (j % 5 == 0);
                if (! major && compact && (j % 2 != 0))
                    continue;
                const float deg = -kDialSweepHalfDeg + (2.0f * kDialSweepHalfDeg * static_cast<float> (j)) / static_cast<float> (ticks);
                const auto p0 = polarPoint (cx, cy, r + 5.0f * s, deg);
                const auto p1 = polarPoint (cx, cy, r + (major ? 10.0f : 6.5f) * s, deg);
                g.setColour (major ? colour::textDim : stroke);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, (major ? 1.65f : 1.1f) * s);
            }

            // 4. Glow halo + background track + active arc
            if (std::fabs (angleRad - zeroRad) > 0.004f)
            {
                const float aMin = std::min (zeroRad, angleRad);
                const float aMax = std::max (zeroRad, angleRad);
                juce::Path activeArc;
                activeArc.addCentredArc (cx, cy, r, r, 0.0f, aMin, aMax, true);

                if (dark && ! owner.bypassed)
                {
                    const std::array<std::pair<float, float>, 3> glows {{ { 13.0f, 0.05f }, { 8.5f, 0.095f }, { 4.8f, 0.19f } }};
                    for (const auto& [gw, ga] : glows)
                    {
                        g.setColour (col.withAlpha (ga));
                        g.strokePath (activeArc, juce::PathStrokeType (gw * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    }
                }
            }

            {
                juce::Path fullTrack;
                fullTrack.addCentredArc (cx, cy, r, r, 0.0f, -kDialSweepHalfRad, kDialSweepHalfRad, true);
                g.setColour (stroke);
                g.strokePath (fullTrack, juce::PathStrokeType ((big ? 4.5f : 3.3f) * s,
                                                               juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
            }

            if (std::fabs (angleRad - zeroRad) > 0.004f)
            {
                juce::Path activeArc;
                activeArc.addCentredArc (cx, cy, r, r, 0.0f, std::min (zeroRad, angleRad), std::max (zeroRad, angleRad), true);
                g.setColour (col);
                g.strokePath (activeArc, juce::PathStrokeType ((big ? 4.8f : 3.7f) * s,
                                                               juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
            }

            // 5. Outer metallic bezel, grooved batten, inner face cap (100% token gradients)
            {
                const float ro = r - 3.0f * s;
                juce::ColourGradient og (dialBase.interpolatedWith (colour::text, dark ? 0.55f : 0.25f), cx, cy - ro,
                                         dialBase.interpolatedWith (shadeCol, 0.55f), cx, cy + ro, false);
                og.addColour (0.35, dialBase);
                og.addColour (0.72, shadeCol);
                g.setGradientFill (og);
                g.fillEllipse (cx - ro, cy - ro, ro * 2.0f, ro * 2.0f);
                g.setColour (shadeCol);
                g.drawEllipse (cx - ro, cy - ro, ro * 2.0f, ro * 2.0f, std::max (0.8f, 1.1f * s));
            }
            {
                const float rb = r - 5.0f * s;
                juce::ColourGradient bgGrad (dialBase.interpolatedWith (colour::text, 0.16f), cx - rb * 0.08f, cy - rb * 0.44f,
                                             shadeCol, cx + rb, cy + rb, true);
                bgGrad.addColour (0.5, dialBase.interpolatedWith (shadeCol, 0.42f));
                g.setGradientFill (bgGrad);
                g.fillEllipse (cx - rb, cy - rb, rb * 2.0f, rb * 2.0f);
                g.setColour (shadeCol);
                g.drawEllipse (cx - rb, cy - rb, rb * 2.0f, rb * 2.0f, std::max (0.8f, 1.1f * s));

                const int rings = big ? 6 : 4;
                g.setColour (shadeCol.interpolatedWith (colour::text, 0.14f));
                for (int j = 0; j < rings; ++j)
                {
                    const float rr = r - (6.0f + static_cast<float> (j) * 1.25f) * s;
                    if (rr > 4.0f)
                        g.drawEllipse (cx - rr, cy - rr, rr * 2.0f, rr * 2.0f, std::max (0.4f, 0.5f * s));
                }
            }
            {
                const float rf = r - (big ? 15.0f : 12.0f) * s;
                const auto hiCap = dark ? dialBase.interpolatedWith (colour::text, 0.15f)
                                        : dialBase.interpolatedWith (colour::raised, 0.65f);
                juce::ColourGradient fgGrad (hiCap, cx - rf * 0.08f, cy - rf * 0.44f,
                                             dialBase.interpolatedWith (shadeCol, 0.45f), cx + rf, cy + rf, true);
                fgGrad.addColour (0.5, dialBase);
                g.setGradientFill (fgGrad);
                g.fillEllipse (cx - rf, cy - rf, rf * 2.0f, rf * 2.0f);
                g.setColour (hair);
                g.drawEllipse (cx - rf, cy - rf, rf * 2.0f, rf * 2.0f, std::max (0.7f, 0.9f * s));
            }

            // 6. Pointer radial tick & glowing bead on arc
            {
                const auto p0 = polarPoint (cx, cy, r - (big ? 15.0f : 12.0f) * s, angleDeg);
                const auto p1 = polarPoint (cx, cy, r - 4.0f * s, angleDeg);
                g.setColour (colour::text);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, (big ? 3.4f : 2.7f) * s);

                const auto bead = polarPoint (cx, cy, r, angleDeg);
                const float br = (big ? 3.8f : 3.2f) * s;
                g.setColour (col);
                g.fillEllipse (bead.x - br, bead.y - br, br * 2.0f, br * 2.0f);
                g.setColour (shadeCol);
                g.drawEllipse (bead.x - br, bead.y - br, br * 2.0f, br * 2.0f, std::max (0.8f, 1.1f * s));
            }

            // 7. Six voice detent dots on Type dial
            if (stepped)
            {
                const int sel = clampVoiceFloat (value);
                for (int j = 0; j < 6; ++j)
                {
                    const float deg = -kDialSweepHalfDeg + (2.0f * kDialSweepHalfDeg * static_cast<float> (j)) / 5.0f;
                    const auto dp = polarPoint (cx, cy, r + 9.0f * s, deg);
                    const float dr = (j == sel ? 3.5f : 2.2f) * s;
                    g.setColour (j == sel ? owner.activeAccentCol() : colour::textDim);
                    g.fillEllipse (dp.x - dr, dp.y - dr, dr * 2.0f, dr * 2.0f);
                    g.setColour (shadeCol);
                    g.drawEllipse (dp.x - dr, dp.y - dr, dr * 2.0f, dr * 2.0f, std::max (0.7f, 1.0f * s));
                }
            }

            // 8. Centered readout inside dial cap
            const float capInnerW = (r - (big ? 17.0f : 14.0f) * s) * 2.0f;
            const auto readoutCol = owner.readableCol (col, dialBase);
            if (stepped)
            {
                const juce::String vName = MrBossView::formatParamValue (mb::typeIndex, value);
                const float fPx = (vName.length() >= 7 ? 11.4f : 12.6f) * s;
                g.setColour (readoutCol);
                g.setFont (font (std::clamp (fPx, 8.0f, 25.0f), Weight::semibold));
                g.drawFittedText (vName,
                                  juce::Rectangle<int> (juce::roundToInt (cx - capInnerW * 0.5f),
                                                        juce::roundToInt (cy - 11.0f * s),
                                                        std::max (12, juce::roundToInt (capInnerW)),
                                                        std::max (12, juce::roundToInt (22.0f * s))),
                                  juce::Justification::centred, 1, 0.72f);
            }
            else if (bipolar)
            {
                float rv = std::round (value * 10.0f) / 10.0f;
                if (std::fabs (rv) < 0.05f)
                    rv = 0.0f;
                const juce::String numStr = (juce::String (rv > 0.0f ? "+" : "") + juce::String (rv, 1)).replace ("-", minusChar());
                g.setColour (readoutCol);
                g.setFont (monoFont (std::clamp (17.0f * s, 9.5f, 34.0f)));
                g.drawFittedText (numStr,
                                  juce::Rectangle<int> (juce::roundToInt (cx - capInnerW * 0.5f),
                                                        juce::roundToInt (cy - 14.0f * s),
                                                        std::max (12, juce::roundToInt (capInnerW)),
                                                        std::max (12, juce::roundToInt (20.0f * s))),
                                  juce::Justification::centred, 1, 0.75f);
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.0f * s, 8.0f, 24.0f), Weight::semibold));
                g.drawText ("dB",
                            juce::Rectangle<int> (juce::roundToInt (cx - capInnerW * 0.5f),
                                                  juce::roundToInt (cy + 5.0f * s),
                                                  std::max (12, juce::roundToInt (capInnerW)),
                                                  std::max (10, juce::roundToInt (15.0f * s))),
                            juce::Justification::centred, false);
            }
            else
            {
                const juce::String pctStr = MrBossView::formatParamValue (paramIdx, value);
                const float fPx = (big ? 20.5f : 17.5f) * s;
                g.setColour (readoutCol);
                g.setFont (monoFont (std::clamp (fPx, 9.5f, 40.0f)));
                g.drawFittedText (pctStr,
                                  juce::Rectangle<int> (juce::roundToInt (cx - capInnerW * 0.5f),
                                                        juce::roundToInt (cy - 12.0f * s),
                                                        std::max (12, juce::roundToInt (capInnerW)),
                                                        std::max (12, juce::roundToInt (24.0f * s))),
                                  juce::Justification::centred, 1, 0.75f);
            }

            // 9. Hover & keyboard focus ring
            if (hovering || focused)
            {
                const float hr = r + 11.5f * s;
                g.setColour (focused ? colour::accent : colour::accent.withAlpha (0.55f));
                g.drawEllipse (cx - hr, cy - hr, hr * 2.0f, hr * 2.0f,
                               std::max (1.2f, (focused ? 2.0f : 1.4f) * s));
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            owner.dismissInlineEditor();
            grabKeyboardFocus();
            dragging = true;
            gestureOpen = false;
            dragStartY = e.position.y;
            dragLastY = e.position.y;
            dragNorm = hi > lo ? (value - lo) / (hi - lo) : 0.0f;
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            if (! gestureOpen && std::fabs (e.position.y - dragStartY) < 2.0f * owner.map.s)
                return;
            const float perFull = (e.mods.isShiftDown() ? 1296.0f : 162.0f) * owner.map.s;
            dragNorm = juce::jlimit (0.0f, 1.0f, dragNorm + (dragLastY - e.position.y) / std::max (24.0f, perFull));
            dragLastY = e.position.y;
            const float v = quantise (lo + dragNorm * (hi - lo));
            if (std::fabs (v - value) < 1.0e-6f)
                return;
            if (! gestureOpen)
            {
                gestureOpen = true;
                owner.beginGesture (paramIdx, true);
            }
            setValue (v, true);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (gestureOpen)
                owner.beginGesture (paramIdx, false);
            gestureOpen = false;
            dragging = false;
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            commitSingleGesture (def);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (w.deltaY == 0.0f)
                return;
            const float st = e.mods.isShiftDown() ? fineStep : step;
            commitSingleGesture (value + (w.deltaY > 0.0f ? 1.0f : -1.0f) * st);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const int code = k.getKeyCode();
            if (code == juce::KeyPress::returnKey || code == juce::KeyPress::spaceKey)
            {
                owner.openInlineValueEditor (paramIdx, *this);
                return true;
            }
            const float st = k.getModifiers().isShiftDown() ? fineStep : step;
            if (code == juce::KeyPress::upKey || code == juce::KeyPress::rightKey)
                return commitSingleGesture (value + st);
            if (code == juce::KeyPress::downKey || code == juce::KeyPress::leftKey)
                return commitSingleGesture (value - st);
            if (code == juce::KeyPress::pageUpKey)
                return commitSingleGesture (value + (stepped ? 1.0f : st * 10.0f));
            if (code == juce::KeyPress::pageDownKey)
                return commitSingleGesture (value - (stepped ? 1.0f : st * 10.0f));
            if (code == juce::KeyPress::homeKey)
                return commitSingleGesture (lo);
            if (code == juce::KeyPress::endKey)
                return commitSingleGesture (hi);
            if (code == juce::KeyPress::backspaceKey || code == juce::KeyPress::deleteKey)
                return commitSingleGesture (def);
            return false;
        }

        MrBossView& owner;
        int slot = 0;
        int paramIdx = 0;

    private:
        [[nodiscard]] float quantise (float v) const noexcept
        {
            if (stepped)
                v = std::round (v);
            else if (bipolar)
                v = std::round (v * 100.0f) / 100.0f;
            else
                v = std::round (v * 1000.0f) / 1000.0f;
            v = juce::jlimit (lo, hi, v);
            return std::fabs (v) < 1.0e-6f ? 0.0f : v;
        }

        bool commitSingleGesture (float v)
        {
            v = quantise (juce::jlimit (lo, hi, v));
            if (std::fabs (v - value) < 1.0e-6f)
                return true;
            owner.beginGesture (paramIdx, true);
            setValue (v, true);
            owner.beginGesture (paramIdx, false);
            return true;
        }

        void updateAccessibleText()
        {
            const juce::String name = kDialGeoms[static_cast<size_t> (slot)].name;
            const juce::String valStr = MrBossView::formatParamValue (paramIdx, value);
            setTooltip (name + " " + dotChar() + " " + valStr
                        + ". Drag vertically, Shift for fine precision, arrow keys, Home/End, double-click to reset, or press Enter to type a value.");
            setDescription (valStr);
        }

        struct CacheKey
        {
            int imgW = 0, imgH = 0, scaleThousandths = 0, valueMilli = 0;
            bool bypassed = false, hovering = false, focused = false, dark = true;
            juce::uint32 col = 0, dialBase = 0, shade = 0, text = 0, textDim = 0, accent = 0;
            bool operator== (const CacheKey&) const = default;
        };

        float lo = 0.0f, hi = 1.0f, def = 0.0f, value = 0.0f;
        float step = 0.01f, fineStep = 0.001f;
        float dragNorm = 0.0f, dragStartY = 0.0f, dragLastY = 0.0f;
        bool stepped = false, bipolar = false, big = false;
        bool dragging = false, gestureOpen = false, hovering = false;
        mutable CacheKey cacheKey;
        mutable juce::Image cacheImage;
    };

    // ---------------------------------------------------------------------------------------------
    struct MrBossView::LabelEditButton final : public juce::Component, public juce::SettableTooltipClient
    {
        LabelEditButton (MrBossView& o, int slotIdx) : owner (o), slot (slotIdx)
        {
            const auto& dg = kDialGeoms[static_cast<size_t> (slot)];
            paramIdx = dg.paramIdx;
            setWantsKeyboardFocus (true);
            setTitle (juce::String ("Edit ") + dg.name);
            setTooltip (juce::String ("Click to type an exact value for ") + dg.name);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const float s = owner.map.s;
            const auto b = getLocalBounds().toFloat();
            const float rad = std::clamp (5.0f * s, 3.0f, 10.0f);
            if (hovering)
            {
                g.setColour (colour::accent.withAlpha (0.10f));
                g.fillRoundedRectangle (b.reduced (1.0f), rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (b.reduced (1.0f), rad, std::max (1.4f, 1.8f * s));
            }
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((owner.isCompact() ? 16.5f : 15.0f) * s, 9.0f, 30.0f), Weight::semibold));
            g.drawFittedText (kDialGeoms[static_cast<size_t> (slot)].name, getLocalBounds(), juce::Justification::centred, 1, 0.8f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()))
                owner.openInlineValueEditor (paramIdx, *this);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                owner.openInlineValueEditor (paramIdx, *this);
                return true;
            }
            return false;
        }

        MrBossView& owner;
        int slot = 0;
        int paramIdx = 0;
        bool hovering = false;
    };

    // ---------------------------------------------------------------------------------------------
    struct MrBossView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrBossView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize editor (50% to 200%)");
            setTooltip ("Drag to resize (50% - 200%). Double-click or press Enter to reset to 100%. Right-click for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float s = owner.map.s;
            if (hovering || dragging)
            {
                g.setColour (colour::accent.withAlpha (0.10f));
                g.fillRoundedRectangle (b.reduced (1.0f), std::clamp (6.0f * s, 3.0f, 10.0f));
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (b.reduced (1.0f), std::clamp (6.0f * s, 3.0f, 10.0f), std::max (1.5f, 1.8f * s));
            }
            const float sz = std::clamp (18.0f * s, 11.0f, 32.0f);
            drawIconArrowsDiagonal (g, b.withSizeKeepingCentre (sz, sz),
                                    (hovering || dragging || hasKeyboardFocus (false)) ? colour::accent : colour::textDim, 1.8f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (*this);
                return;
            }
            dragging = true;
            startScale = owner.currentScale();
            startScreen = e.getScreenPosition();
            owner.draggingScale = true;
            owner.liveDragScale = startScale;
            owner.repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto delta = e.getScreenPosition() - startScreen;
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrBossView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrBossView::baseHeight);
            const float next = MrBossView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            owner.liveDragScale = next;
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            dragging = false;
            owner.draggingScale = false;
            owner.repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrBossView::defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (owner.onScaleRequested)
                    owner.onScaleRequested (MrBossView::defaultScale);
                return true;
            }
            return false;
        }

        MrBossView& owner;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // ---------------------------------------------------------------------------------------------
    /** Inline scrollable Controls - 6 drawer (mirrors PluginChrome ControlsDrawer inside host window). */
    struct MrBossView::ControlsDrawer final : public juce::Component
    {
        struct ParamRow final : public juce::Component
        {
            ParamRow (MrBossView& o, int idx, const dsp::ParamSpec& sp)
                : owner (o), paramIdx (idx), spec (sp), toggle ("On", "Off", colour::accent)
            {
                if (idx == mb::typeIndex)
                {
                    for (int i = 0; i < mb::typeCount; ++i)
                        choice.addItem (kVoicings[static_cast<size_t> (i)].name, i + 1);
                    choice.setTitle (spec.name);
                    choice.onChange = [this]
                    {
                        if (syncing)
                            return;
                        const int sel = choice.getSelectedId() - 1;
                        if (sel >= 0 && sel < mb::typeCount)
                            owner.selectVoice (sel);
                    };
                    addAndMakeVisible (choice);
                }
                else if (spec.toggle)
                {
                    toggle.setTitle (spec.name);
                    toggle.setClickingTogglesState (false);
                    toggle.onClick = [this]
                    {
                        if (paramIdx == mb::oversample4xIndex)
                            owner.setOversample4x (owner.param (mb::oversample4xIndex) < 0.5f);
                        else if (paramIdx == mb::activeIndex)
                            owner.togglePower();
                    };
                    addAndMakeVisible (toggle);
                }
                else
                {
                    slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                    slider.setRange (spec.min, spec.max, 0.0);
                    slider.setDoubleClickReturnValue (true, spec.defaultValue);
                    slider.setTitle (spec.name);
                    slider.onDragStart = [this]
                    {
                        dragging = true;
                        owner.beginGesture (paramIdx, true);
                    };
                    slider.onDragEnd = [this]
                    {
                        owner.beginGesture (paramIdx, false);
                        dragging = false;
                    };
                    slider.onValueChange = [this]
                    {
                        if (syncing)
                            return;
                        const float v = static_cast<float> (slider.getValue());
                        currentVal = v;
                        if (dragging)
                            owner.setParam (paramIdx, v, false);
                        else
                        {
                            owner.beginGesture (paramIdx, true);
                            owner.setParam (paramIdx, v, false);
                            owner.beginGesture (paramIdx, false);
                        }
                        repaint();
                    };
                    addAndMakeVisible (slider);
                }
            }

            void setValue (float v, bool hostBypassed)
            {
                syncing = true;
                currentVal = v;
                if (paramIdx == mb::typeIndex)
                    choice.setSelectedId (clampVoiceFloat (v) + 1, juce::dontSendNotification);
                else if (spec.toggle)
                    toggle.setToggleState (paramIdx == mb::activeIndex ? (! hostBypassed && v >= 0.5f) : (v >= 0.5f),
                                           juce::dontSendNotification);
                else if (! slider.isMouseButtonDown())
                    slider.setValue (v, juce::dontSendNotification);
                syncing = false;
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds();
                g.setColour (colour::hairline);
                g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);

                auto left = r.removeFromLeft (156);
                g.setColour (colour::text);
                g.setFont (font (type::label, Weight::medium));
                g.drawText (spec.name, left.reduced (6, 0), juce::Justification::centredLeft, true);

                auto right = r.removeFromRight (116);
                g.setColour (ensureContrast (colour::accent, colour::panel, 4.5));
                g.setFont (monoFont (type::caption));
                g.drawText (MrBossView::formatParamValue (paramIdx, currentVal),
                            right.reduced (6, 0), juce::Justification::centredRight, true);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromLeft (160);
                r.removeFromRight (120);
                if (paramIdx == mb::typeIndex)
                    choice.setBounds (r.reduced (4, 4));
                else if (spec.toggle)
                    toggle.setBounds (r.withSizeKeepingCentre (std::min (96, r.getWidth()), 24));
                else
                    slider.setBounds (r.reduced (4, 4));
            }

            MrBossView& owner;
            int paramIdx = 0;
            dsp::ParamSpec spec;
            float currentVal = 0.0f;
            bool syncing = false;
            bool dragging = false;
            juce::Slider slider;
            PillSwitch toggle;
            juce::ComboBox choice;
        };

        struct RowContainer final : public juce::Component
        {
            static constexpr int rowH = 34;
            juce::OwnedArray<ParamRow> rows;

            void layoutRows (int width)
            {
                const int w = std::max (240, width);
                int y = 0;
                for (auto* r : rows)
                {
                    r->setBounds (0, y, w, rowH);
                    y += rowH;
                }
                setSize (w, std::max (rowH, y));
            }
        };

        explicit ControlsDrawer (MrBossView& o)
            : owner (o), container (std::make_unique<RowContainer>())
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Boss - All Controls (6)");

            closeBtn.setTooltip ("Close controls drawer (Esc)");
            closeBtn.onClick = [this] { owner.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            const auto& specs = mb::specs();
            for (size_t i = 0; i < specs.size(); ++i)
            {
                auto* row = container->rows.add (new ParamRow (owner, static_cast<int> (i), specs[i]));
                container->addAndMakeVisible (row);
            }

            viewport.setViewedComponent (container.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        ~ControlsDrawer() override { viewport.setViewedComponent (nullptr, false); }

        void syncFromOwner()
        {
            const bool hostByp = (owner.effect() != nullptr && owner.effect()->bypassed);
            for (int i = 0; i < container->rows.size(); ++i)
                container->rows[i]->setValue (owner.param (i), hostByp);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float rad = std::clamp (12.0f * owner.map.s, 6.0f, 18.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, rad);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.5f);

            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Mr Boss " + dotChar() + " All Controls (6)",
                        hdr.withTrimmedRight (80), juce::Justification::centredLeft, true);

            g.setColour (colour::hairline);
            g.fillRect (12, 44, getWidth() - 24, 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            auto body = getLocalBounds().reduced (12, 10).withTrimmedTop (40);
            viewport.setBounds (body);
            container->layoutRows (std::max (240, body.getWidth() - viewport.getScrollBarThickness() - 2));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setControlsDrawerOpen (false);
                return true;
            }
            return false;
        }

        MrBossView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<RowContainer> container;
    };

    // ---------------------------------------------------------------------------------------------
    /** Non-modal in-editor Help overlay (never spawns a native X11 DialogWindow on headless Linux). */
    struct MrBossView::HelpOverlay final : public juce::Component
    {
        explicit HelpOverlay (MrBossView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Boss Help");

            closeBtn.setTooltip ("Close help (Esc)");
            closeBtn.onClick = [this] { owner.setHelpOverlayOpen (false); };
            addAndMakeVisible (closeBtn);

            if (const auto* g = guides::find ("mr-boss"))
            {
                page = std::make_unique<GuidePage> (*g);
                viewport.setViewedComponent (page.get(), false);
            }
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        ~HelpOverlay() override { viewport.setViewedComponent (nullptr, false); }

        void refreshTheme()
        {
            if (page != nullptr)
            {
                const int w = std::max (200, viewport.getMaximumVisibleWidth());
                page->setSize (w, page->layoutFor (w));
            }
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float rad = std::clamp (12.0f * owner.map.s, 6.0f, 18.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, rad);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.5f);

            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Mr Boss " + dotChar() + " Control Guide",
                        hdr.withTrimmedRight (80), juce::Justification::centredLeft, true);

            g.setColour (colour::hairline);
            g.fillRect (12, 44, getWidth() - 24, 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            auto body = getLocalBounds().reduced (12, 10).withTrimmedTop (40);
            viewport.setBounds (body);
            refreshTheme();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setHelpOverlayOpen (false);
                return true;
            }
            return false;
        }

        MrBossView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<GuidePage> page;
    };

    // ---------------------------------------------------------------------------------------------
    /** Non-modal in-editor Save User Preset overlay (stays strictly inside host window). */
    struct MrBossView::SavePresetOverlay final : public juce::Component
    {
        explicit SavePresetOverlay (MrBossView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Save Mr Boss User Preset");

            nameEdit.setSelectAllWhenFocused (true);
            nameEdit.setTextToShowWhenEmpty ("My Boss Sound", colour::textFaint);
            nameEdit.onReturnKey = [this] { commitSave(); };
            nameEdit.onEscapeKey = [this] { setVisible (false); };
            addAndMakeVisible (nameEdit);

            saveBtn.onClick = [this] { commitSave(); };
            cancelBtn.onClick = [this] { setVisible (false); };
            addAndMakeVisible (saveBtn);
            addAndMakeVisible (cancelBtn);
        }

        void openWithSuggestion (const juce::String& suggestion)
        {
            statusMsg.clear();
            nameEdit.setText (suggestion, false);
            applyTheme();
            setVisible (true);
            toFront (true);
            nameEdit.grabKeyboardFocus();
            repaint();
        }

        void applyTheme()
        {
            nameEdit.setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            nameEdit.setColour (juce::TextEditor::textColourId, colour::text);
            nameEdit.setColour (juce::TextEditor::outlineColourId, colour::lineStrong);
            nameEdit.setFont (font (type::body, Weight::medium));
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Save Mr Boss User Preset", 16, 12, getWidth() - 32, 24, juce::Justification::centredLeft, true);

            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText ("Saves sound settings to your preset library. Active / Bypass stays with the insert.",
                        16, 38, getWidth() - 32, 20, juce::Justification::centredLeft, true);

            if (statusMsg.isNotEmpty())
            {
                g.setColour (colour::danger);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText (statusMsg, 16, 98, getWidth() - 32, 18, juce::Justification::centredLeft, true);
            }
        }

        void resized() override
        {
            nameEdit.setBounds (16, 64, getWidth() - 32, 28);
            cancelBtn.setBounds (getWidth() - 164, getHeight() - 40, 70, 28);
            saveBtn.setBounds (getWidth() - 86, getHeight() - 40, 70, 28);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                setVisible (false);
                return true;
            }
            return false;
        }

        void commitSave()
        {
            const auto nm = nameEdit.getText().trim();
            if (owner.saveUserPresetDirect (nm))
            {
                setVisible (false);
            }
            else
            {
                statusMsg = "Use 1 to 64 characters without / \\ : * ? \" < > | or ..";
                repaint();
            }
        }

        MrBossView& owner;
        juce::TextEditor nameEdit;
        juce::TextButton saveBtn { "Save" };
        juce::TextButton cancelBtn { "Cancel" };
        juce::String statusMsg;
    };

    // =============================================================================================
    // Scale persistence
    // =============================================================================================
    float MrBossView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrBossDefaultScale, static_cast<double> (defaultScale));
        return (std::isfinite (saved) && saved > 0.0) ? clampScale (static_cast<float> (saved)) : defaultScale;
    }

    void MrBossView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrBossDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrBossView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrBossDefaultScale);
        props.saveIfNeeded();
    }

    // =============================================================================================
    // Construction & Lifecycle
    // =============================================================================================
    MrBossView::MrBossView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        spectrumDb.fill (-90.0f);
        cachedHarmonicsDb.fill (-60.0f);

        for (size_t i = 0; i < values.size(); ++i)
        {
            const auto* sp = specAt (static_cast<int> (i));
            values[i] = sanitizeParam (static_cast<int> (i), sp != nullptr ? sp->defaultValue : 0.0f);
        }

        {
            const auto env = juce::SystemStats::getEnvironmentVariable ("MS_REDUCED_MOTION", "0").trim().toLowerCase();
            juce::PropertiesFile props (setup::appSettingsOptions());
            reducedMotion = (env == "1" || env == "true" || env == "yes")
                            || props.getBoolValue (setup::key::reducedMotion, false);
        }

        // Header interactive hit buttons
        prevBtn = std::make_unique<HitButton> (*this, "Previous preset", "Previous Mr Boss preset (sound settings only)", 7.0f);
        prevBtn->onClick = [this] { stepPreset (-1); };

        presetBtn = std::make_unique<HitButton> (*this, "Search presets", "Search and browse factory and user Mr Boss presets", 4.0f);
        presetBtn->onClick = [this] { openPresetBrowser(); };

        nextBtn = std::make_unique<HitButton> (*this, "Next preset", "Next Mr Boss preset (sound settings only)", 7.0f);
        nextBtn->onClick = [this] { stepPreset (1); };

        restoreBtn = std::make_unique<HitButton> (*this, "Restore active bank to preset",
                                                  "Restore active bank to the last loaded preset (preserves the other A/B bank and Active state)", 8.0f);
        restoreBtn->onClick = [this] { restoreActiveBankToPreset(); };

        bankABtn = std::make_unique<HitButton> (*this, "Select comparison bank A", "Switch to A/B comparison bank A", 6.0f);
        bankABtn->onClick = [this] { selectBank (0); };

        bankBBtn = std::make_unique<HitButton> (*this, "Select comparison bank B", "Switch to A/B comparison bank B", 6.0f);
        bankBBtn->onClick = [this] { selectBank (1); };

        copyBtn = std::make_unique<HitButton> (*this, "Copy active bank", "Copy the active A/B bank to the other bank without changing the active bank", 8.0f);
        copyBtn->onClick = [this] { copyActiveBankToOther(); };

        powerBtn = std::make_unique<HitButton> (*this, "Active / Bypass", "Toggle processing Active / Bypass (10 ms click-free true bypass)", 12.0f);
        powerBtn->onClick = [this] { togglePower(); };

        for (auto* b : { prevBtn.get(), presetBtn.get(), nextBtn.get(), restoreBtn.get(),
                         bankABtn.get(), bankBBtn.get(), copyBtn.get(), powerBtn.get() })
            addAndMakeVisible (*b);

        // Voice strip (6 linked cards)
        for (int i = 0; i < numVoices; ++i)
        {
            voiceCards[static_cast<size_t> (i)] = std::make_unique<VoiceCard> (*this, i);
            addAndMakeVisible (*voiceCards[static_cast<size_t> (i)]);
        }

        // Harmonics view mode toggle (local UI state only)
        waveViewBtn = std::make_unique<HitButton> (*this, "Shaped waveform view", "Show 0.7-peak sine shaped waveform (local display mode)", 4.0f);
        waveViewBtn->onClick = [this] { setHarmonicBarsMode (false); };

        barsViewBtn = std::make_unique<HitButton> (*this, "Harmonic bars view", "Show harmonics 1-10 in dB relative to fundamental (local display mode)", 4.0f);
        barsViewBtn->onClick = [this] { setHarmonicBarsMode (true); };

        addAndMakeVisible (*waveViewBtn);
        addAndMakeVisible (*barsViewBtn);

        // Lower controls: 4 dials + 4 editable labels + 1x/4x oversampling
        for (int i = 0; i < 4; ++i)
        {
            dials[static_cast<size_t> (i)] = std::make_unique<DialControl> (*this, i);
            dialLabels[static_cast<size_t> (i)] = std::make_unique<LabelEditButton> (*this, i);
            addAndMakeVisible (*dials[static_cast<size_t> (i)]);
            addAndMakeVisible (*dialLabels[static_cast<size_t> (i)]);
        }

        os1xBtn = std::make_unique<HitButton> (*this, "1x direct oversampling", "1x direct mode: 0 samples latency", 4.0f);
        os1xBtn->onClick = [this] { setOversample4x (false); };

        os4xBtn = std::make_unique<HitButton> (*this, "4x oversampling", "4x polyphase oversampling: 16 samples latency (PDC compensated)", 4.0f);
        os4xBtn->onClick = [this] { setOversample4x (true); };

        addAndMakeVisible (*os1xBtn);
        addAndMakeVisible (*os4xBtn);

        // Footer interactive buttons
        controlsBtn = std::make_unique<HitButton> (*this, "All 6 controls", "Open scrollable drawer with all 6 Mr Boss parameters", 6.0f);
        controlsBtn->onClick = [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); };

        initBtn = std::make_unique<HitButton> (*this, "Initialize bank", "Reset sound parameters to Init - Default (Silky, 30% Drive; Active unchanged)", 6.0f);
        initBtn->onClick = [this] { applyInit(); };

        saveBtn = std::make_unique<HitButton> (*this, "Save user preset", "Save current sound settings as a user preset", 6.0f);
        saveBtn->onClick = [this] { promptSaveUserPreset(); };

        deleteBtn = std::make_unique<HitButton> (*this, "Delete user preset", "Delete the active user preset (factory presets are protected)", 6.0f);
        deleteBtn->onClick = [this] { promptDeleteUserPreset(); };

        helpBtn = std::make_unique<HitButton> (*this, "Control guide", "Open the Mr Boss walkthroughs and control guide (F1)", 6.0f);
        helpBtn->onClick = [this] { showHelp(); };

        zoomBtn = std::make_unique<HitButton> (*this, "Interface scale", "Choose editor zoom (50% - 200%) or set default size", 6.0f);
        zoomBtn->onClick = [this] { showScaleMenu (*zoomBtn); };

        resizeHandle = std::make_unique<ResizeHandle> (*this);

        for (auto* b : { controlsBtn.get(), initBtn.get(), saveBtn.get(), deleteBtn.get(), helpBtn.get(), zoomBtn.get() })
            addAndMakeVisible (*b);
        addAndMakeVisible (*resizeHandle);

        // Inline overlays (added last so they sit above all controls when visible)
        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        controlsDrawer->setVisible (false);
        addChildComponent (*controlsDrawer);

        helpOverlay = std::make_unique<HelpOverlay> (*this);
        helpOverlay->setVisible (false);
        addChildComponent (*helpOverlay);

        saveOverlay = std::make_unique<SavePresetOverlay> (*this);
        saveOverlay->setVisible (false);
        addChildComponent (*saveOverlay);

        // Deterministic keyboard focus order matching visual reading order
        int fo = 1;
        for (auto* c : std::initializer_list<juce::Component*> {
                 prevBtn.get(), presetBtn.get(), nextBtn.get(), restoreBtn.get(),
                 bankABtn.get(), bankBBtn.get(), copyBtn.get(), powerBtn.get() })
            c->setExplicitFocusOrder (fo++);
        for (auto& vc : voiceCards)
            vc->setExplicitFocusOrder (fo++);
        waveViewBtn->setExplicitFocusOrder (fo++);
        barsViewBtn->setExplicitFocusOrder (fo++);
        for (int i = 0; i < 4; ++i)
        {
            dials[static_cast<size_t> (i)]->setExplicitFocusOrder (fo++);
            dialLabels[static_cast<size_t> (i)]->setExplicitFocusOrder (fo++);
        }
        os1xBtn->setExplicitFocusOrder (fo++);
        os4xBtn->setExplicitFocusOrder (fo++);
        for (auto* c : std::initializer_list<juce::Component*> {
                 controlsBtn.get(), initBtn.get(), saveBtn.get(), deleteBtn.get(),
                 helpBtn.get(), zoomBtn.get(), resizeHandle.get() })
            c->setExplicitFocusOrder (fo++);

        studio.addListener (this);
        refresh();
        updateTimerState();
    }

    MrBossView::~MrBossView()
    {
        stopTimer();
        dismissInlineEditor();
        studio.removeListener (this);
    }

    // =============================================================================================
    // Model access & parameter editing
    // =============================================================================================
    model::Effect* MrBossView::effect() const { return studio.project().findEffect (effectId); }

    int MrBossView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    double MrBossView::hostSampleRate() const noexcept
    {
        const double sr = studio.player().sampleRateInUse();
        return (std::isfinite (sr) && sr >= 8000.0) ? sr : 48000.0;
    }

    juce::String MrBossView::currentChannelLabel() const
    {
        const int ch = channel();
        if (ch <= 0)
            return "Master";
        const auto& mixer = studio.project().mixer;
        if (ch < static_cast<int> (mixer.size()))
        {
            const auto nm = juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str()).trim();
            return nm.isNotEmpty() ? ("Ch " + juce::String (ch) + " " + nm) : ("Ch " + juce::String (ch));
        }
        return "Ch " + juce::String (ch);
    }

    float MrBossView::param (int index) const noexcept
    {
        return (index >= 0 && static_cast<size_t> (index) < values.size())
                   ? values[static_cast<size_t> (index)]
                   : 0.0f;
    }

    void MrBossView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrBossView::setParam (int index, float value, bool checkpoint)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        const float v = sanitizeParam (index, value);
        values[static_cast<size_t> (index)] = v;
        invalidateCurveCache();
        const std::string pid (std::string_view (sp->id));
        edit ([pid, v] (model::Effect& e) { e.params[pid] = v; }, checkpoint);
    }

    void MrBossView::setChoice (int index, float value)
    {
        const float sv = sanitizeParam (index, value);
        if (std::fabs (param (index) - sv) < 1.0e-6f)
            return;
        beginGesture (index, true);
        setParam (index, sv, false);
        beginGesture (index, false);
    }

    void MrBossView::beginGesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        if (begin)
            studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    void MrBossView::selectVoice (int voiceIndex)
    {
        setChoice (mb::typeIndex, static_cast<float> (clampVoice (voiceIndex)));
    }

    void MrBossView::setOversample4x (bool enabled)
    {
        setChoice (mb::oversample4xIndex, enabled ? 1.0f : 0.0f);
    }

    void MrBossView::togglePower()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const bool nowBypassed = e->bypassed || param (mb::activeIndex) < 0.5f;
        beginGesture (mb::activeIndex, true);
        edit ([nowBypassed] (model::Effect& fx)
        {
            if (nowBypassed)
            {
                fx.bypassed = false;
                fx.params["active"] = 1.0f;
            }
            else
            {
                fx.params["active"] = 0.0f;
            }
        }, false);
        beginGesture (mb::activeIndex, false);
    }

    void MrBossView::setHarmonicBarsMode (bool barsMode)
    {
        if (showHarmonicBars == barsMode)
            return;
        showHarmonicBars = barsMode;
        invalidateCurveCache();
        if (waveViewBtn != nullptr)
            waveViewBtn->setToggle (! showHarmonicBars);
        if (barsViewBtn != nullptr)
            barsViewBtn->setToggle (showHarmonicBars);
        repaint();
    }

    // =============================================================================================
    // Genuine insert telemetry & non-destructive stereo sample tap
    // =============================================================================================
    void MrBossView::setPreviewTelemetry (float inputLevel, float outputLevel, float /*driveActivity*/)
    {
        previewActive = true;
        telemetryLive = true;
        inPeakLinear = std::max (0.0f, std::isfinite (inputLevel) ? inputLevel : 0.0f);
        outPeakLinear = std::max (0.0f, std::isfinite (outputLevel) ? outputLevel : 0.0f);
        repaint();
    }

    void MrBossView::clearPreviewTelemetry()
    {
        previewActive = false;
        inPeakLinear = 0.0f;
        outPeakLinear = 0.0f;
        telemetryLive = false;
        repaint();
    }

    void MrBossView::pushInsertSamples (const float* inL, const float* inR,
                                        const float* outL, const float* outR,
                                        int numSamples, double sampleRate)
    {
        if (numSamples <= 0 || outL == nullptr)
        {
            clearInsertTap();
            return;
        }

        float pkIn = 0.0f;
        float pkOut = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            if (inL != nullptr && std::isfinite (inL[i]))
                pkIn = std::max (pkIn, std::fabs (inL[i]));
            if (inR != nullptr && std::isfinite (inR[i]))
                pkIn = std::max (pkIn, std::fabs (inR[i]));
            if (std::isfinite (outL[i]))
                pkOut = std::max (pkOut, std::fabs (outL[i]));
            if (outR != nullptr && std::isfinite (outR[i]))
                pkOut = std::max (pkOut, std::fabs (outR[i]));
        }

        previewActive = true;
        telemetryLive = std::max (pkIn, pkOut) > 1.0e-6f;
        inPeakLinear = pkIn;
        outPeakLinear = pkOut;

        measureOutputSpectrum (outL, outR, numSamples, sampleRate);
        repaint();
    }

    void MrBossView::measureOutputSpectrum (const float* outL, const float* outR, int numSamples, double sampleRate)
    {
        // Compute genuine windowed output spectrum across 281 log-spaced bands (20 Hz..20 kHz)
        constexpr int kFftSize = 4096;
        const double sr = (std::isfinite (sampleRate) && sampleRate >= 8000.0) ? sampleRate : hostSampleRate();
        std::vector<float> pwr (static_cast<size_t> (kFftSize / 2), 0.0f);
        std::vector<float> re (static_cast<size_t> (kFftSize), 0.0f);
        std::vector<float> im (static_cast<size_t> (kFftSize), 0.0f);

        const int start = std::max (0, numSamples - kFftSize);
        const int count = std::min (numSamples, kFftSize);
        const int channels = (outR != nullptr) ? 2 : 1;

        for (int ch = 0; ch < channels; ++ch)
        {
            const float* src = (ch == 0) ? outL : outR;
            std::fill (re.begin(), re.end(), 0.0f);
            std::fill (im.begin(), im.end(), 0.0f);
            for (int i = 0; i < count; ++i)
            {
                const float x = std::isfinite (src[start + i]) ? src[start + i] : 0.0f;
                const float win = 0.5f - 0.5f * std::cos (static_cast<float> (kTwoPi * static_cast<double> (i) / static_cast<double> (kFftSize)));
                re[static_cast<size_t> (i)] = x * win;
            }
            runRadix2Fft (re, im);
            const float normScale = 8.0f / (static_cast<float> (kFftSize) * static_cast<float> (kFftSize));
            for (size_t k = 0; k < pwr.size(); ++k)
                pwr[k] += (re[k] * re[k] + im[k] * im[k]) * normScale;
        }

        std::array<float, spectrumBins> rawDb {};
        for (int i = 0; i < spectrumBins; ++i)
        {
            const double fHz = 20.0 * std::pow (1000.0, static_cast<double> (i) / static_cast<double> (spectrumBins - 1));
            const double binF = fHz * static_cast<double> (kFftSize) / sr;
            const int bLo = std::clamp (static_cast<int> (std::lround (binF * 0.9875)), 1, kFftSize / 2 - 1);
            const int bHi = std::clamp (static_cast<int> (std::lround (binF * 1.0125)), bLo, kFftSize / 2 - 1);
            float peakPwr = 0.0f;
            for (int b = bLo; b <= bHi; ++b)
                peakPwr = std::max (peakPwr, pwr[static_cast<size_t> (b)]);
            rawDb[static_cast<size_t> (i)] = std::max (-90.0f, 10.0f * std::log10 (peakPwr + 1.0e-12f));
        }

        for (int i = 0; i < spectrumBins; ++i)
        {
            const float prev = rawDb[static_cast<size_t> (std::max (0, i - 1))];
            const float cur = rawDb[static_cast<size_t> (i)];
            const float next = rawDb[static_cast<size_t> (std::min (spectrumBins - 1, i + 1))];
            spectrumDb[static_cast<size_t> (i)] = 0.25f * (prev + 2.0f * cur + next);
        }

        insertSpectrumValid = true;
    }

    void MrBossView::pollInsertSpectrum()
    {
        const auto* fx = studio.player().builtInEffect (effectId);
        const double now = juce::Time::getMillisecondCounterHiRes();
        const bool fresh = insertFeed.poll (fx, now);
        if (fresh && (! reducedMotion || now - lastSpectrumMs >= 250.0))
        {
            lastSpectrumMs = now;
            const auto before = spectrumDb;
            std::vector<float> l (4096), r (4096);
            fx->insertTap().readLatest (4096, nullptr, nullptr, l.data(), r.data());
            const bool hadSpectrum = insertSpectrumValid;
            measureOutputSpectrum (l.data(), r.data(), 4096, hostSampleRate());
            if (hadSpectrum && ! reducedMotion)   // rises at once, falls slowly enough to read
                for (size_t i = 0; i < spectrumDb.size(); ++i)
                    spectrumDb[i] = std::max (spectrumDb[i], before[i] - 1.6f);
            repaint();
        }
        else if (insertSpectrumValid && ! insertFeed.isLive())
        {
            insertSpectrumValid = false;
            spectrumDb.fill (-90.0f);
            repaint();
        }
    }

    void MrBossView::clearInsertTap()
    {
        previewActive = false;
        insertSpectrumValid = false;
        telemetryLive = false;
        inPeakLinear = 0.0f;
        outPeakLinear = 0.0f;
        spectrumDb.fill (-90.0f);
        repaint();
    }

    void MrBossView::setReducedMotion (bool reduced)
    {
        reducedMotion = reduced;
        repaint();
    }

    // =============================================================================================
    // Presets, Restore, Init, Save, Delete (user-only) & A/B Compare
    // =============================================================================================
    void MrBossView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = mb::specs();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrBoss))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.group = juce::String::fromUTF8 (p.group.c_str());
            entry.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrBoss, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitizeParam (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }

        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrBoss))
        {
            if (u.type != dsp::EffectType::mrBoss)
                continue;
            PresetEntry entry;
            entry.name = u.name;
            entry.group = "Your presets";
            entry.readOnly = false;
            entry.file = u.file;
            const auto vals = effectPresets::valuesFor (u);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = sanitizeParam (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (entry));
        }
        presetsLoaded = true;
    }

    void MrBossView::applyPresetByIndex (int idx)
    {
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;
        const auto chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetName = chosen.name;

        // Remember restore baseline for the active bank ONLY (sound params only)
        std::map<std::string, float> soundBaseline;
        int i = 0;
        for (const auto& sp : mb::specs())
        {
            if (isSoundParam (i))
                if (const auto it = chosen.params.find (sp.id); it != chosen.params.end())
                    soundBaseline[sp.id] = it->second;
            ++i;
        }
        const size_t slot = static_cast<size_t> (activeAbSlot);
        bankRestoreParams[slot] = soundBaseline;
        bankRestoreName[slot] = chosen.name;
        bankRestoreValid[slot] = true;

        // Preset recall modifies ONLY sound parameters: Active / Bypass is untouched.
        edit ([soundBaseline] (model::Effect& fx)
        {
            for (const auto& [k, v] : soundBaseline)
                fx.params[k] = v;
        }, true);
        studio.setMessage ("Mr Boss preset: " + chosen.name);
    }

    void MrBossView::applyInit()
    {
        if (effect() == nullptr)
            return;
        const auto defMap = defaultSoundMap();
        activePresetIndex = 0;
        lastLoadedPresetName = "Init - Default";
        const size_t slot = static_cast<size_t> (activeAbSlot);
        bankRestoreParams[slot] = defMap;
        bankRestoreName[slot] = "Init - Default";
        bankRestoreValid[slot] = true;

        // Init recalls Silky at 30% Drive, 100% Mix, 0 dB Out, 4x OS; Active is untouched.
        edit ([defMap] (model::Effect& fx)
        {
            for (const auto& [k, v] : defMap)
                fx.params[k] = v;
        }, true);
        studio.setMessage ("Mr Boss: reset to Init - Default.");
    }

    void MrBossView::restoreActiveBankToPreset()
    {
        if (effect() == nullptr)
            return;
        const size_t slot = static_cast<size_t> (activeAbSlot);
        const auto target = bankRestoreValid[slot] ? bankRestoreParams[slot] : defaultSoundMap();
        lastLoadedPresetName = bankRestoreValid[slot] ? bankRestoreName[slot] : juce::String ("Init - Default");

        // Restore resets active bank ONLY to its baseline preset, leaving the other bank and Active untouched.
        edit ([target] (model::Effect& fx)
        {
            for (const auto& [k, v] : target)
                fx.params[k] = v;
        }, true);
        studio.setMessage ("Mr Boss: restored " + lastLoadedPresetName + ".");
    }

    void MrBossView::stepPreset (int delta)
    {
        reloadPresets();
        if (presetEntries.empty() || effect() == nullptr)
            return;
        const int count = static_cast<int> (presetEntries.size());
        int anchorIdx = activePresetIndex;
        if (anchorIdx < 0 || anchorIdx >= count)
        {
            anchorIdx = -1;
            for (int i = 0; i < count; ++i)
                if (presetEntries[static_cast<size_t> (i)].name == lastLoadedPresetName)
                    anchorIdx = i;
        }
        const int next = anchorIdx >= 0
                             ? ((anchorIdx + delta) % count + count) % count
                             : (delta >= 0 ? 0 : count - 1);
        applyPresetByIndex (next);
    }

    void MrBossView::openPresetBrowser()
    {
        if (presetBtn != nullptr)
            EffectPresetView::open (studio, effectId, *presetBtn);
    }

    bool MrBossView::canDeleteCurrentPreset() const noexcept
    {
        return activePresetIndex >= 0
               && static_cast<size_t> (activePresetIndex) < presetEntries.size()
               && ! presetEntries[static_cast<size_t> (activePresetIndex)].readOnly;
    }

    void MrBossView::promptSaveUserPreset()
    {
        if (effect() == nullptr || saveOverlay == nullptr)
            return;
        setControlsDrawerOpen (false);
        setHelpOverlayOpen (false);
        const juce::String suggestion = lastLoadedPresetName.isNotEmpty()
                                            ? (lastLoadedPresetName + " Custom")
                                            : juce::String ("My Boss Sound");
        saveOverlay->openWithSuggestion (suggestion);
    }

    bool MrBossView::saveUserPresetDirect (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return false;
        const juce::String name = rawName.trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf ("/\\:*?\"<>|") || name.contains (".."))
        {
            studio.setMessage ("Mr Boss: use a preset name of 1 to 64 characters without / \\ : * ? \" < > | or ..");
            return false;
        }

        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrBoss;
        p.name = name;
        for (const auto& sp : mb::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = it != live.end() ? it->second : sp.defaultValue;
        }
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrBoss);
        const auto saved = effectPresets::save (folder, p);
        if (saved.failed())
        {
            studio.setMessage (saved.getErrorMessage());
            return false;
        }
        lastLoadedPresetName = name;
        const size_t slot = static_cast<size_t> (activeAbSlot);
        bankRestoreParams[slot].clear();
        int idx = 0;
        for (const auto& sp : mb::specs())
        {
            if (isSoundParam (idx))
                bankRestoreParams[slot][sp.id] = p.params[sp.id];
            ++idx;
        }
        bankRestoreName[slot] = name;
        bankRestoreValid[slot] = true;

        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr Boss: saved user preset " + name + ".");
        return true;
    }

    void MrBossView::promptDeleteUserPreset()
    {
        if (! canDeleteCurrentPreset())
            return;
        deleteCurrentUserPresetDirect();
    }

    bool MrBossView::deleteCurrentUserPresetDirect()
    {
        if (! canDeleteCurrentPreset())
            return false;
        const auto entry = presetEntries[static_cast<size_t> (activePresetIndex)];
        if (entry.readOnly)
            return false;

        juce::File target = entry.file;
        if (target == juce::File())
        {
            const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrBoss);
            target = effectPresets::fileFor (folder, entry.name);
        }
        if (target.existsAsFile() && ! target.deleteFile())
        {
            studio.setMessage ("Mr Boss: could not delete preset " + entry.name + ".");
            return false;
        }

        // Preserve current sound settings after deletion; reset baseline if it pointed to deleted preset
        activePresetIndex = -1;
        for (size_t b = 0; b < 2u; ++b)
        {
            if (bankRestoreName[b] == entry.name)
            {
                bankRestoreValid[b] = false;
                bankRestoreName[b] = "Init - Default";
                bankRestoreParams[b] = defaultSoundMap();
            }
        }
        if (lastLoadedPresetName == entry.name)
            lastLoadedPresetName.clear();

        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr Boss: deleted user preset " + entry.name + ".");
        return true;
    }

    void MrBossView::updatePresetLabel (const std::map<std::string, float>& live)
    {
        int matched = -1;
        for (size_t i = 0; i < presetEntries.size(); ++i)
        {
            if (soundEqual (live, presetEntries[i].params))
            {
                matched = static_cast<int> (i);
                break;
            }
        }

        if (matched >= 0)
        {
            activePresetIndex = matched;
            lastLoadedPresetName = presetEntries[static_cast<size_t> (matched)].name;
            presetLabel = lastLoadedPresetName;
            const size_t slot = static_cast<size_t> (activeAbSlot);
            if (! bankRestoreValid[slot])
            {
                bankRestoreParams[slot].clear();
                int idx = 0;
                for (const auto& sp : mb::specs())
                {
                    if (isSoundParam (idx))
                        bankRestoreParams[slot][sp.id] = presetEntries[static_cast<size_t> (matched)].params[sp.id];
                    ++idx;
                }
                bankRestoreName[slot] = lastLoadedPresetName;
                bankRestoreValid[slot] = true;
            }
        }
        else
        {
            activePresetIndex = -1;
            const bool isInitModified = lastLoadedPresetName.isEmpty() || lastLoadedPresetName == "Init - Default";
            presetLabel = isInitModified ? juce::String ("Custom *") : (lastLoadedPresetName + " *");
        }
    }

    void MrBossView::captureActiveSlot()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const auto live = captureParams (*e);
        auto& dst = abSlots[static_cast<size_t> (activeAbSlot)];
        dst.clear();
        int i = 0;
        for (const auto& sp : mb::specs())
        {
            if (isSoundParam (i))
                dst[sp.id] = live.at (sp.id);
            ++i;
        }
        if (! abInitialized)
        {
            abSlots[1u - static_cast<size_t> (activeAbSlot)] = dst;
            abInitialized = true;
        }
    }

    void MrBossView::selectBank (int bankIndex)
    {
        bankIndex = juce::jlimit (0, 1, bankIndex);
        if (effect() == nullptr || bankIndex == activeAbSlot)
            return;
        captureActiveSlot();
        activeAbSlot = bankIndex;
        const auto snapshot = abSlots[static_cast<size_t> (bankIndex)];
        // Sound parameters only: Active stays global across A/B switches.
        edit ([snapshot] (model::Effect& fx)
        {
            for (const auto& [k, v] : snapshot)
                fx.params[k] = v;
        }, true);
        studio.setMessage (bankIndex == 0 ? "Mr Boss: compare bank A." : "Mr Boss: compare bank B.");
    }

    void MrBossView::copyActiveBankToOther()
    {
        if (effect() == nullptr)
            return;
        captureActiveSlot();
        const size_t src = static_cast<size_t> (activeAbSlot);
        const size_t dst = 1u - src;
        abSlots[dst] = abSlots[src];
        bankRestoreParams[dst] = bankRestoreParams[src];
        bankRestoreName[dst] = bankRestoreName[src];
        bankRestoreValid[dst] = bankRestoreValid[src];
        studio.setMessage (activeAbSlot == 0 ? "Mr Boss: copied A to B." : "Mr Boss: copied B to A.");
        syncControls();
    }

    // =============================================================================================
    // Inline exact value entry, Controls Drawer, Help Overlay, Scale Menu
    // =============================================================================================
    bool MrBossView::commitValueText (int paramIndex, const juce::String& text)
    {
        const auto parsed = parseParamInput (paramIndex, text);
        if (! parsed.has_value())
            return false;
        const float sv = sanitizeParam (paramIndex, *parsed);
        if (std::fabs (param (paramIndex) - sv) < 1.0e-6f)
            return true;
        beginGesture (paramIndex, true);
        setParam (paramIndex, sv, false);
        beginGesture (paramIndex, false);
        return true;
    }

    void MrBossView::openInlineValueEditor (int paramIndex, juce::Component& anchor)
    {
        dismissInlineEditor();
        if (paramIndex == mb::typeIndex)
        {
            juce::PopupMenu menu;
            const int cur = clampVoiceFloat (param (mb::typeIndex));
            for (int i = 0; i < mb::typeCount; ++i)
                menu.addItem (i + 1, juce::String (kVoicings[static_cast<size_t> (i)].name) + " (" + formatBandRange (i) + ")",
                              true, i == cur);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                                [safe = juce::Component::SafePointer<MrBossView> (this)] (int res)
                                {
                                    if (safe != nullptr && res >= 1 && res <= mb::typeCount)
                                        safe->selectVoice (res - 1);
                                });
            return;
        }

        inlineEditorParam = paramIndex;
        inlineEditor = std::make_unique<juce::TextEditor>();
        inlineEditor->setJustification (juce::Justification::centred);
        inlineEditor->setFont (monoFont (std::clamp (13.0f * map.s, 10.0f, 20.0f)));
        inlineEditor->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
        inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
        inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
        inlineEditor->setText (formatParamValue (paramIndex, param (paramIndex)).replace (minusChar(), "-"), false);
        inlineEditor->selectAll();
        inlineEditor->onReturnKey = [this]
        {
            if (inlineEditor != nullptr)
            {
                const auto txt = inlineEditor->getText();
                const int pidx = inlineEditorParam;
                dismissInlineEditor();
                (void) commitValueText (pidx, txt);
            }
        };
        inlineEditor->onEscapeKey = [this] { dismissInlineEditor(); };
        inlineEditor->onFocusLost = [this]
        {
            if (inlineEditor != nullptr)
            {
                const auto txt = inlineEditor->getText();
                const int pidx = inlineEditorParam;
                dismissInlineEditor();
                (void) commitValueText (pidx, txt);
            }
        };

        auto bounds = anchor.getBounds().expanded (4, 2);
        bounds = bounds.constrainedWithin (getLocalBounds().reduced (6));
        inlineEditor->setBounds (bounds);
        addAndMakeVisible (*inlineEditor);
        inlineEditor->toFront (true);
        inlineEditor->grabKeyboardFocus();
    }

    void MrBossView::dismissInlineEditor()
    {
        if (inlineEditor != nullptr)
        {
            removeChildComponent (inlineEditor.get());
            inlineEditor.reset();
        }
        inlineEditorParam = -1;
    }

    void MrBossView::setControlsDrawerOpen (bool open)
    {
        if (controlsDrawer == nullptr)
            return;
        dismissInlineEditor();
        if (open)
        {
            setHelpOverlayOpen (false);
            if (saveOverlay != nullptr)
                saveOverlay->setVisible (false);
            controlsDrawer->syncFromOwner();
        }
        controlsDrawer->setVisible (open);
        if (controlsBtn != nullptr)
            controlsBtn->setToggle (open);
        if (open)
        {
            controlsDrawer->toFront (true);
            controlsDrawer->grabKeyboardFocus();
        }
        repaint();
    }

    bool MrBossView::isControlsDrawerOpen() const noexcept
    {
        return controlsDrawer != nullptr && controlsDrawer->isVisible();
    }

    void MrBossView::setHelpOverlayOpen (bool open)
    {
        if (helpOverlay == nullptr)
            return;
        dismissInlineEditor();
        if (open)
        {
            setControlsDrawerOpen (false);
            if (saveOverlay != nullptr)
                saveOverlay->setVisible (false);
            helpOverlay->refreshTheme();
        }
        helpOverlay->setVisible (open);
        if (helpBtn != nullptr)
            helpBtn->setToggle (open);
        if (open)
        {
            helpOverlay->toFront (true);
            helpOverlay->grabKeyboardFocus();
        }
        repaint();
    }

    bool MrBossView::isHelpOverlayOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    void MrBossView::showHelp()
    {
        setHelpOverlayOpen (! isHelpOverlayOpen());
    }

    std::unique_ptr<juce::Component> MrBossView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-boss");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<StandaloneHelpContent> (*guide);
        content->setSize (std::max (240, width), std::max (180, height));
        return content;
    }

    void MrBossView::showScaleMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1001, "Set Current Size as Default");
        menu.addItem (1002, "Reset Default Size");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrBossView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                {
                                    MrBossView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr Boss: saved " + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "% as the default size for new windows.");
                                }
                                else if (result == 1002)
                                {
                                    MrBossView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr Boss: default size for new windows reset to 100%. This window is unchanged.");
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    // =============================================================================================
    // Sync, Refresh, Timer & Cache Management
    // =============================================================================================
    void MrBossView::projectChanged() { refresh(); }

    void MrBossView::libraryChanged()
    {
        presetsLoaded = false;
        if (const auto* e = effect())
        {
            reloadPresets();
            updatePresetLabel (captureParams (*e));
            syncControls();
        }
    }

    void MrBossView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            clearInsertTap();
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        const auto live = captureParams (*e);
        int i = 0;
        for (const auto& sp : mb::specs())
        {
            values[static_cast<size_t> (i)] = live.at (sp.id);
            ++i;
        }
        bypassed = e->bypassed || values[static_cast<size_t> (mb::activeIndex)] < 0.5f;

        captureActiveSlot();
        if (! presetsLoaded)
            reloadPresets();
        updatePresetLabel (live);
        invalidateCurveCache();
        syncControls();
    }

    void MrBossView::syncControls()
    {
        const int vIdx = clampVoiceFloat (param (mb::typeIndex));
        for (int i = 0; i < numVoices; ++i)
            if (voiceCards[static_cast<size_t> (i)] != nullptr)
                voiceCards[static_cast<size_t> (i)]->setSelected (i == vIdx);

        for (auto& d : dials)
            if (d != nullptr && ! d->isDragging())
                d->setValue (param (d->paramIdx), false);

        const bool os4 = param (mb::oversample4xIndex) >= 0.5f;
        if (os1xBtn != nullptr) os1xBtn->setToggle (! os4);
        if (os4xBtn != nullptr) os4xBtn->setToggle (os4);
        if (waveViewBtn != nullptr) waveViewBtn->setToggle (! showHarmonicBars);
        if (barsViewBtn != nullptr) barsViewBtn->setToggle (showHarmonicBars);
        if (bankABtn != nullptr) bankABtn->setToggle (activeAbSlot == 0);
        if (bankBBtn != nullptr) bankBBtn->setToggle (activeAbSlot == 1);
        if (copyBtn != nullptr)
            copyBtn->setTooltip (activeAbSlot == 0 ? "Copy Bank A into Bank B" : "Copy Bank B into Bank A");
        if (powerBtn != nullptr)
        {
            powerBtn->setToggle (! bypassed);
            powerBtn->setTooltip (juce::String (bypassed ? "Bypassed" : "Active")
                                  + ". Click to switch (10 ms click-free true bypass; sound settings unchanged).");
        }
        if (deleteBtn != nullptr)
        {
            const bool canDel = canDeleteCurrentPreset();
            deleteBtn->setEnabled (canDel);
            deleteBtn->setTooltip (canDel ? "Delete active user preset"
                                          : "Only user presets can be deleted (factory presets are protected)");
        }
        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->syncFromOwner();

        repaint();
    }

    void MrBossView::updateTimerState()
    {
        if (isVisible() && isShowing())
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else
        {
            if (isTimerRunning())
                stopTimer();
        }
    }

    void MrBossView::visibilityChanged()
    {
        updateTimerState();
    }

    void MrBossView::triggerTimerTickForTest()
    {
        timerCallback();
    }

    void MrBossView::timerCallback()
    {
        bool paramChanged = false;
        if (const int ch = channel(); ch >= 0)
        {
            int i = 0;
            for (const auto& sp : mb::specs())
            {
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, sp.id))
                {
                    const float sv = sanitizeParam (i, *v);
                    if (std::fabs (sv - values[static_cast<size_t> (i)]) > 1.0e-4f)
                    {
                        values[static_cast<size_t> (i)] = sv;
                        paramChanged = true;
                    }
                }
                ++i;
            }
        }
        if (paramChanged)
        {
            bypassed = (effect() != nullptr && effect()->bypassed) || values[static_cast<size_t> (mb::activeIndex)] < 0.5f;
            invalidateCurveCache();
            syncControls();
        }

        if (! previewActive)
        {
            pollInsertSpectrum();
            mb::Telemetry tel;
            bool have = false;
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                tel = mb::readTelemetry (*fx);
                have = true;
            }
            const float rawIn = (have && std::isfinite (tel.inputPeak)) ? std::max (0.0f, tel.inputPeak) : 0.0f;
            const float rawOut = (have && std::isfinite (tel.outputPeak)) ? std::max (0.0f, tel.outputPeak) : 0.0f;
            const bool audible = have && std::max (rawIn, rawOut) > 1.0e-5f;

            const float alpha = reducedMotion ? 1.0f : (audible ? 0.45f : 0.25f);
            const float prevIn = inPeakLinear;
            const float prevOut = outPeakLinear;
            inPeakLinear = audible ? (inPeakLinear + (rawIn - inPeakLinear) * alpha)
                                   : (inPeakLinear * (reducedMotion ? 0.0f : 0.72f));
            outPeakLinear = audible ? (outPeakLinear + (rawOut - outPeakLinear) * alpha)
                                    : (outPeakLinear * (reducedMotion ? 0.0f : 0.72f));
            if (inPeakLinear < 1.0e-6f) inPeakLinear = 0.0f;
            if (outPeakLinear < 1.0e-6f) outPeakLinear = 0.0f;
            const bool wasLive = telemetryLive;
            telemetryLive = audible || inPeakLinear > 1.0e-6f || outPeakLinear > 1.0e-6f;
            lastTel = tel;

            if (wasLive != telemetryLive || std::fabs (inPeakLinear - prevIn) + std::fabs (outPeakLinear - prevOut) > 5.0e-4f)
                repaint (map.rect (740.0f, 382.0f, 205.0f, 68.0f).expanded (2));
        }
    }

    void MrBossView::lookAndFeelChanged()
    {
        invalidateCurveCache();
        if (helpOverlay != nullptr)
            helpOverlay->refreshTheme();
        if (saveOverlay != nullptr)
            saveOverlay->applyTheme();
        syncControls();
        repaint();
    }

    void MrBossView::mouseDown (const juce::MouseEvent& e)
    {
        dismissInlineEditor();
        if (e.mods.isPopupMenu())
            showScaleMenu (*this);
    }

    bool MrBossView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::F1Key)
        {
            showHelp();
            return true;
        }
        if (k == juce::KeyPress::escapeKey)
        {
            if (inlineEditor != nullptr)
            {
                dismissInlineEditor();
                return true;
            }
            if (isHelpOverlayOpen())
            {
                setHelpOverlayOpen (false);
                return true;
            }
            if (isControlsDrawerOpen())
            {
                setControlsDrawerOpen (false);
                return true;
            }
            if (saveOverlay != nullptr && saveOverlay->isVisible())
            {
                saveOverlay->setVisible (false);
                return true;
            }
        }
        return false;
    }

    // =============================================================================================
    // Semantic Look Colour Derivation (100% ms::ui::colour::* tokens, ZERO hardcoded hex/Colours)
    // =============================================================================================
    juce::Colour MrBossView::hairlineCol() const noexcept
    {
        return colour::raised.interpolatedWith (colour::text, 0.19f);
    }

    juce::Colour MrBossView::strokeCol() const noexcept
    {
        return colour::raised.interpolatedWith (colour::text, 0.27f);
    }

    juce::Colour MrBossView::surfaceCol() const noexcept
    {
        return colour::raised.interpolatedWith (colour::text, 0.055f);
    }

    juce::Colour MrBossView::activeAccentCol() const noexcept
    {
        return bypassed ? colour::textDim : colour::accent;
    }

    juce::Colour MrBossView::cyanCol() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark
                   ? colour::band4.interpolatedWith (colour::band5, 0.48f).interpolatedWith (colour::text, 0.16f)
                   : colour::band4.interpolatedWith (colour::accent, 0.42f);
    }

    juce::Colour MrBossView::goldCol() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return currentLook().dark
                   ? colour::band6.interpolatedWith (colour::text, 0.14f)
                   : colour::band6;
    }

    juce::Colour MrBossView::onAccentInk() const noexcept
    {
        return ensureContrast (colour::onAccent, colour::accent, 4.5);
    }

    juce::Colour MrBossView::readableCol (juce::Colour c, juce::Colour bg) const noexcept
    {
        const auto tinted = c.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.45f);
        return ensureContrast (tinted, bg, 4.5);
    }

    // =============================================================================================
    // Layout & Static Path Cache
    // =============================================================================================
    void MrBossView::layoutAll()
    {
        const float W = static_cast<float> (std::max (1, getWidth()));
        const float H = static_cast<float> (std::max (1, getHeight()));
        const float scale = std::min (W / static_cast<float> (baseWidth), H / static_cast<float> (baseHeight));
        map.sx = scale;
        map.sy = scale;
        map.s = scale;
        map.ox = (W - static_cast<float> (baseWidth) * scale) * 0.5f;
        map.oy = (H - static_cast<float> (baseHeight) * scale) * 0.5f;

        // Header buttons (matching exact SVG hit boxes)
        prevBtn->setBounds    (map.rect (262.0f, 16.0f,  38.0f, 38.0f));
        presetBtn->setBounds  (map.rect (300.0f, 16.0f, 246.0f, 38.0f));
        nextBtn->setBounds    (map.rect (546.0f, 16.0f,  38.0f, 38.0f));
        restoreBtn->setBounds (map.rect (592.0f, 16.0f,  38.0f, 38.0f));
        bankABtn->setBounds   (map.rect (652.0f, 16.0f,  39.5f, 38.0f));
        bankBBtn->setBounds   (map.rect (691.5f, 16.0f,  39.5f, 38.0f));
        copyBtn->setBounds    (map.rect (738.0f, 16.0f,  72.0f, 38.0f));
        powerBtn->setBounds   (map.rect (824.0f, 15.0f, 122.0f, 40.0f));

        // Voice strip (6 cards: 12 + 157*j, 78, 151, 55)
        for (int j = 0; j < numVoices; ++j)
            voiceCards[static_cast<size_t> (j)]->setBounds (map.rect (12.0f + 157.0f * static_cast<float> (j), 78.0f, 151.0f, 55.0f));

        // Harmonics mode switch (855, 147, 81, 22)
        waveViewBtn->setBounds (map.rect (855.0f, 146.0f, 40.5f, 24.0f));
        barsViewBtn->setBounds (map.rect (895.5f, 146.0f, 40.5f, 24.0f));

        // 4 rotary dials & clickable labels
        for (int i = 0; i < 4; ++i)
        {
            const auto& dg = kDialGeoms[static_cast<size_t> (i)];
            const float pad = dg.r + 14.0f;
            dials[static_cast<size_t> (i)]->setBounds (map.rect (dg.cx - pad, dg.cy - pad, pad * 2.0f, pad * 2.0f));
            dialLabels[static_cast<size_t> (i)]->setBounds (map.rect (dg.cx - 54.0f, 431.0f, 108.0f, 23.0f));
        }

        // Oversampling 1x | 4x switch
        os1xBtn->setBounds (map.rect (755.0f, 345.0f, 88.0f, 31.0f));
        os4xBtn->setBounds (map.rect (843.0f, 345.0f, 88.0f, 31.0f));

        // Footer hit boxes
        controlsBtn->setBounds (map.rect (12.0f,  469.0f, 129.0f, 34.0f));
        initBtn->setBounds     (map.rect (157.0f, 469.0f,  45.0f, 34.0f));
        saveBtn->setBounds     (map.rect (207.0f, 469.0f,  76.0f, 34.0f));
        deleteBtn->setBounds   (map.rect (287.0f, 469.0f,  70.0f, 34.0f));
        helpBtn->setBounds     (map.rect (464.0f, 469.0f,  71.0f, 34.0f));
        zoomBtn->setBounds     (map.rect (797.0f, 469.0f, 102.0f, 34.0f));
        resizeHandle->setBounds (map.rect (904.0f, 467.0f, 54.0f, 39.0f));

        // Overlays constrained strictly inside editor body
        const auto overlayBounds = map.rect (24.0f, 76.0f, 912.0f, 382.0f);
        controlsDrawer->setBounds (overlayBounds);
        helpOverlay->setBounds (overlayBounds);
        const auto saveRect = map.rect (260.0f, 164.0f, 440.0f, 168.0f);
        saveOverlay->setBounds (saveRect);

        invalidateCurveCache();
    }

    void MrBossView::resized()
    {
        dismissInlineEditor();
        layoutAll();
        syncControls();
    }

    void MrBossView::rebuildCurveCacheIfNeeded()
    {
        const int vIdx = clampVoiceFloat (param (mb::typeIndex));
        const float drive = param (mb::driveIndex);
        const bool os4 = param (mb::oversample4xIndex) >= 0.5f;
        const double sr = hostSampleRate();
        const auto lookId = currentLook().id;

        if (! curveCacheDirty
            && cachedType == vIdx
            && std::fabs (cachedDrive - drive) < 1.0e-5f
            && cachedOs4x == os4
            && std::fabs (cachedSr - sr) < 1.0
            && cachedBars == showHarmonicBars
            && cachedW == getWidth()
            && cachedH == getHeight()
            && cachedLookId == lookId)
            return;

        cachedType = vIdx;
        cachedDrive = drive;
        cachedOs4x = os4;
        cachedSr = sr;
        cachedBars = showHarmonicBars;
        cachedW = getWidth();
        cachedH = getHeight();
        cachedLookId = lookId;
        curveCacheDirty = false;

        // 1. Mid Response tone curve (260 log-spaced points, 20 Hz..20 kHz)
        cachedToneCurve.clear();
        auto respY = [&] (double fHz) -> float
        {
            const double dbVal = std::clamp (computeToneResponseDb (vIdx, drive, os4, fHz, sr), -8.0, 8.0);
            return map.py (static_cast<float> (230.0 - 6.25 * dbVal));
        };
        constexpr int tonePts = 260;
        for (int k = 0; k <= tonePts; ++k)
        {
            const double u = static_cast<double> (k) / static_cast<double> (tonePts);
            const double fHz = 20.0 * std::pow (1000.0, u);
            const float x = map.px (static_cast<float> (54.0 + 429.0 * u));
            const float y = respY (fHz);
            if (k == 0)
                cachedToneCurve.startNewSubPath (x, y);
            else
                cachedToneCurve.lineTo (x, y);
        }
        const double bellHz = kVoicings[static_cast<size_t> (vIdx)].peakHz;
        cachedBellPoint = { map.px (freqToGraphX (bellHz)), respY (bellHz) };

        // 2. Transfer shaper curve (120 points, normalized by max(|f(-1)|, |f(1)|))
        cachedTransferCurve.clear();
        const float fNeg = std::fabs (evaluateShaper (vIdx, drive, -1.0f));
        const float fPos = std::fabs (evaluateShaper (vIdx, drive, 1.0f));
        const float tScale = 1.0f / std::max (1.0e-5f, std::max (fNeg, fPos));
        constexpr int transPts = 120;
        for (int k = 0; k <= transPts; ++k)
        {
            const float u = static_cast<float> (k) / static_cast<float> (transPts);
            const float x = map.px (531.0f + 154.0f * u);
            const float yVal = evaluateShaper (vIdx, drive, 2.0f * u - 1.0f) * tScale;
            const float y = map.py (235.5f - 54.5f * yVal);
            if (k == 0)
                cachedTransferCurve.startNewSubPath (x, y);
            else
                cachedTransferCurve.lineTo (x, y);
        }

        // 3. Harmonics waveform or 10-bar spectrum
        cachedRefSine.clear();
        cachedShapedWave.clear();
        if (! showHarmonicBars)
        {
            const float wNeg = std::fabs (evaluateShaper (vIdx, drive, -0.7f));
            const float wPos = std::fabs (evaluateShaper (vIdx, drive, 0.7f));
            const float wNorm = 0.99f / std::max (1.0e-5f, std::max (wNeg, wPos));
            constexpr int refPts = 180;
            for (int k = 0; k <= refPts; ++k)
            {
                const float u = static_cast<float> (k) / static_cast<float> (refPts);
                const float x = map.px (734.0f + 193.0f * u);
                const float y = map.py (235.5f - 51.0f * std::sin (static_cast<float> (kTwoPi * 3.0 * static_cast<double> (u))));
                if (k == 0)
                    cachedRefSine.startNewSubPath (x, y);
                else
                    cachedRefSine.lineTo (x, y);
            }
            constexpr int wavePts = 240;
            for (int k = 0; k <= wavePts; ++k)
            {
                const float u = static_cast<float> (k) / static_cast<float> (wavePts);
                const float x = map.px (734.0f + 193.0f * u);
                const float sIn = 0.7f * std::sin (static_cast<float> (kTwoPi * 3.0 * static_cast<double> (u)));
                const float y = map.py (235.5f - 51.0f * wNorm * evaluateShaper (vIdx, drive, sIn));
                if (k == 0)
                    cachedShapedWave.startNewSubPath (x, y);
                else
                    cachedShapedWave.lineTo (x, y);
            }
        }
        else
        {
            cachedHarmonicsDb = computeHarmonicLevelsDb (vIdx, drive);
        }
    }

    // =============================================================================================
    // Painting
    // =============================================================================================
    void MrBossView::paintChassisAndHeader (juce::Graphics& g) const
    {
        const float s = map.s;
        const bool compact = isCompact();
        const auto hair = hairlineCol();
        const auto stroke = strokeCol();

        // Outer chassis (1, 1, 958, 506, rx=15)
        const auto chassis = map.rectF (1.0f, 1.0f, 958.0f, 506.0f);
        const float outerRad = std::clamp (15.0f * s, 7.0f, 28.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (chassis, outerRad);
        g.setColour (stroke);
        g.drawRoundedRectangle (chassis, outerRad, std::max (0.9f, 1.25f * s));

        // Header bar fill (2, 2, 956, 66) + hairline y=68
        g.setColour (colour::raised);
        g.fillRoundedRectangle (map.rectF (2.0f, 2.0f, 956.0f, 66.0f), std::max (5.0f, outerRad - 1.0f));
        g.fillRect (map.rectF (2.0f, 49.0f, 956.0f, 19.0f));
        g.setColour (hair);
        g.drawLine (map.px (3.0f), map.py (68.0f), map.px (957.0f), map.py (68.0f), std::max (0.8f, 1.0f * s));

        // 5-bar waveform identity badge (16, 15, 40, 40, rx=10)
        const auto badge = map.rectF (16.0f, 15.0f, 40.0f, 40.0f);
        const float badgeRad = std::clamp (10.0f * s, 5.0f, 18.0f);
        g.setColour (colour::raised.interpolatedWith (colour::accent, 0.09f));
        g.fillRoundedRectangle (badge, badgeRad);
        g.setColour (colour::raised.interpolatedWith (colour::accent, 0.29f));
        g.drawRoundedRectangle (badge, badgeRad, std::max (0.8f, 1.0f * s));

        constexpr std::array<float, 5> barHalfH { 5.0f, 10.0f, 14.0f, 8.0f, 4.0f };
        g.setColour (colour::accent);
        for (size_t j = 0; j < barHalfH.size(); ++j)
        {
            const float bx = map.px (26.0f + static_cast<float> (j) * 5.0f);
            g.drawLine (bx, map.py (35.0f - barHalfH[j]), bx, map.py (35.0f + barHalfH[j]), std::max (1.4f, 2.7f * s));
        }

        // Title & subtitle
        g.setColour (colour::text);
        if (compact)
        {
            g.setFont (font (std::clamp (21.5f * s, 11.0f, 40.0f), Weight::semibold));
            g.drawFittedText ("Mr Boss", map.rect (67.0f, 16.0f, 188.0f, 38.0f), juce::Justification::centredLeft, 1, 0.78f);
        }
        else
        {
            g.setFont (font (std::clamp (18.0f * s, 10.5f, 36.0f), Weight::semibold));
            g.drawFittedText ("Mr Boss", map.rect (67.0f, 14.0f, 190.0f, 24.0f), juce::Justification::centredLeft, 1, 0.78f);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (10.85f * s, 7.5f, 22.0f), Weight::medium));
            g.drawFittedText ("Mid-frequency saturator & sweetener", map.rect (67.0f, 38.0f, 192.0f, 18.0f),
                              juce::Justification::centredLeft, 1, 0.78f);
        }

        // Unified preset bar (262, 16, 322, 38, rx=8)
        const float btnRad = std::clamp (8.0f * s, 4.0f, 14.0f);
        const auto presetPill = map.rectF (262.0f, 16.0f, 322.0f, 38.0f);
        g.setColour (colour::control);
        g.fillRoundedRectangle (presetPill, btnRad);
        g.setColour (stroke);
        g.drawRoundedRectangle (presetPill, btnRad, std::max (0.8f, 1.0f * s));

        tabler::draw (g, tabler::Icon::chevronLeft,  map.rectF (272.5f, 26.5f, 17.0f, 17.0f), colour::text, 1.8f);
        tabler::draw (g, tabler::Icon::chevronRight, map.rectF (556.5f, 26.5f, 17.0f, 17.0f), colour::text, 1.8f);
        g.setColour (hair);
        g.drawLine (map.px (300.0f), map.py (22.0f), map.px (300.0f), map.py (48.0f), std::max (0.8f, 1.0f * s));
        g.drawLine (map.px (546.0f), map.py (22.0f), map.px (546.0f), map.py (48.0f), std::max (0.8f, 1.0f * s));
        tabler::draw (g, tabler::Icon::search, map.rectF (309.0f, 27.0f, 16.0f, 16.0f), colour::textDim, 1.8f);
        drawIconChevronDown (g, map.rectF (523.0f, 28.0f, 14.0f, 14.0f), colour::textDim, 1.8f);

        g.setColour (colour::text);
        const float presetFontPx = compact ? 14.5f : (presetLabel.length() >= 22 ? 12.0f : 13.0f);
        g.setFont (font (std::clamp (presetFontPx * s, 8.5f, 26.0f), Weight::semibold));
        g.drawText (presetLabel, map.rect (332.0f, 18.0f, 186.0f, 34.0f), juce::Justification::centredLeft, true);

        // Restore button (592, 16, 38, 38, rx=8)
        const auto restoreRect = map.rectF (592.0f, 16.0f, 38.0f, 38.0f);
        g.setColour (colour::control);
        g.fillRoundedRectangle (restoreRect, btnRad);
        g.setColour (stroke);
        g.drawRoundedRectangle (restoreRect, btnRad, std::max (0.8f, 1.0f * s));
        tabler::draw (g, tabler::Icon::restore, map.rectF (601.5f, 25.5f, 19.0f, 19.0f), colour::text, 1.8f);

        // Divider (x=641)
        g.setColour (hair);
        g.drawLine (map.px (641.0f), map.py (19.0f), map.px (641.0f), map.py (51.0f), std::max (0.8f, 1.0f * s));

        // A | B comparison pill (652, 16, 79, 38, rx=8)
        const auto abTrack = map.rectF (652.0f, 16.0f, 79.0f, 38.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (abTrack, btnRad);
        g.setColour (stroke);
        g.drawRoundedRectangle (abTrack, btnRad, std::max (0.8f, 1.0f * s));

        const auto abActive = map.rectF (655.0f + 36.0f * static_cast<float> (activeAbSlot), 19.0f, 37.0f, 32.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (abActive, std::clamp (6.0f * s, 3.0f, 11.0f));

        g.setFont (font (std::clamp ((compact ? 15.5f : 14.0f) * s, 9.0f, 28.0f), Weight::semibold));
        g.setColour (activeAbSlot == 0 ? onAccentInk() : colour::textDim);
        g.drawText ("A", map.rect (655.0f, 19.0f, 37.0f, 32.0f), juce::Justification::centred, false);
        g.setColour (activeAbSlot == 1 ? onAccentInk() : colour::textDim);
        g.drawText ("B", map.rect (691.0f, 19.0f, 37.0f, 32.0f), juce::Justification::centred, false);

        // Copy button (738, 16, 72, 38, rx=8)
        const auto copyRect = map.rectF (738.0f, 16.0f, 72.0f, 38.0f);
        g.setColour (colour::control);
        g.fillRoundedRectangle (copyRect, btnRad);
        g.setColour (stroke);
        g.drawRoundedRectangle (copyRect, btnRad, std::max (0.8f, 1.0f * s));
        g.setColour (colour::text);
        g.setFont (font (std::clamp (14.0f * s, 8.5f, 26.0f), Weight::semibold));
        g.drawText (activeAbSlot == 0 ? "A" : "B", map.rect (742.0f, 18.0f, 24.0f, 34.0f), juce::Justification::centred, false);
        tabler::draw (g, tabler::Icon::copyArrowRight, map.rectF (766.5f, 27.5f, 15.0f, 15.0f), colour::text, 1.8f);
        g.drawText (activeAbSlot == 0 ? "B" : "A", map.rect (782.0f, 18.0f, 24.0f, 34.0f), juce::Justification::centred, false);

        // Divider (x=821)
        g.setColour (hair);
        g.drawLine (map.px (821.0f), map.py (19.0f), map.px (821.0f), map.py (51.0f), std::max (0.8f, 1.0f * s));

        // Active / Bypass pill switch
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 14.5f : 13.0f) * s, 8.5f, 26.0f), Weight::semibold));
        const juce::String pwrText = ! bypassed ? "Active" : (compact ? "Bypass" : "Bypassed");
        g.drawFittedText (pwrText, map.rect (824.0f, 18.0f, 64.0f, 34.0f), juce::Justification::centredRight, 1, 0.8f);

        const auto swTrack = map.rectF (896.0f, 23.0f, 48.0f, 24.0f);
        const float swRad = swTrack.getHeight() * 0.5f;
        g.setColour (! bypassed ? colour::accent : colour::control);
        g.fillRoundedRectangle (swTrack, swRad);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (swTrack, swRad, std::max (0.8f, 1.0f * s));

        const float thumbR = 8.2f * s;
        const float thumbCx = map.px (! bypassed ? 932.0f : 908.0f);
        const float thumbCy = map.py (35.0f);
        g.setColour (! bypassed ? onAccentInk() : colour::textDim);
        g.fillEllipse (thumbCx - thumbR, thumbCy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
    }

    void MrBossView::paintMidResponseCard (juce::Graphics& g) const
    {
        const float s = map.s;
        const bool compact = isCompact();
        const int vIdx = clampVoiceFloat (param (mb::typeIndex));
        const auto& v = kVoicings[static_cast<size_t> (vIdx)];
        const auto hair = hairlineCol();
        const auto acc = activeAccentCol();
        const auto cy = cyanCol();

        // Card metal frame (12, 141, 491, 167, rx=10)
        const auto card = map.rectF (12.0f, 141.0f, 491.0f, 167.0f);
        const float cardRad = std::clamp (10.0f * s, 5.0f, 18.0f);
        {
            juce::ColourGradient cg (colour::raised.interpolatedWith (colour::text, 0.05f), card.getX(), card.getY(),
                                     colour::raised.interpolatedWith (colour::canvas, 0.12f), card.getX(), card.getBottom(), false);
            cg.addColour (0.5, colour::raised);
            g.setGradientFill (cg);
            g.fillRoundedRectangle (card, cardRad);
            g.setColour (hair);
            g.drawRoundedRectangle (card, cardRad, std::max (0.8f, 1.0f * s));
        }

        // Card header & voice tag
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 13.0f : 12.1f) * s, 8.0f, 24.0f), Weight::semibold));
        g.drawText ("MID RESPONSE", map.rect (25.0f, 148.0f, 150.0f, 20.0f), juce::Justification::centredLeft, false);

        const juce::String caption = compact
                                         ? juce::String (v.tagB)
                                         : (juce::String (v.tagA) + "  " + dotChar() + "  " + v.tagB);
        g.setColour (readableCol (acc, colour::raised));
        g.setFont (font (std::clamp ((compact ? 13.0f : 12.4f) * s, 8.0f, 24.0f), Weight::semibold));
        g.drawFittedText (caption, map.rect (176.0f, 148.0f, 313.0f, 20.0f), juce::Justification::centredRight, 1, 0.78f);

        // Plot well (24, 174, 466, 123, rx=6)
        const auto plot = map.rectF (24.0f, 174.0f, 466.0f, 123.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, std::clamp (6.0f * s, 3.0f, 12.0f));
        g.setColour (hair);
        g.drawRoundedRectangle (plot, std::clamp (6.0f * s, 3.0f, 12.0f), std::max (0.8f, 1.0f * s));

        // Shaded saturation passband [bandHpHz, bandLpHz]
        const float bx1 = freqToGraphX (v.bandHpHz);
        const float bx2 = freqToGraphX (v.bandLpHz);
        g.setColour (colour::canvas.interpolatedWith (acc, currentLook().dark ? 0.11f : 0.14f));
        g.fillRoundedRectangle (map.rectF (bx1, 179.0f, bx2 - bx1, 102.0f), std::clamp (2.0f * s, 1.0f, 4.0f));

        // Horizontal dB grid (+8, +4, 0, -4, -8)
        const std::array<juce::String, 3> dbLabels { "+8", "0", minusChar() + "8" };
        g.setFont (font (std::clamp (11.5f * s, 7.5f, 22.0f), Weight::medium));
        for (int j = 0; j <= 4; ++j)
        {
            const float ly = 180.0f + 25.0f * static_cast<float> (j);
            g.setColour (colour::canvas.interpolatedWith (colour::text, j == 2 ? 0.24f : 0.10f));
            g.drawLine (map.px (54.0f), map.py (ly), map.px (483.0f), map.py (ly), std::max (0.7f, 1.0f * s));
            if (j % 2 == 0)
            {
                g.setColour (colour::textDim);
                g.drawText (dbLabels[static_cast<size_t> (j / 2)],
                            map.rect (26.0f, ly - 8.0f, 22.0f, 16.0f),
                            juce::Justification::centredRight, false);
            }
        }

        // Vertical log frequency grid & labels
        constexpr std::array<double, 10> freqs { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 };
        g.setFont (font (std::clamp (10.9f * s, 7.5f, 21.0f), Weight::medium));
        for (const double fHz : freqs)
        {
            const float lx = freqToGraphX (fHz);
            g.setColour (colour::canvas.interpolatedWith (colour::text, 0.10f));
            g.drawLine (map.px (lx), map.py (180.0f), map.px (lx), map.py (281.0f), std::max (0.7f, 1.0f * s));

            if (fHz != 50.0 && fHz != 200.0 && fHz != 10000.0)
            {
                const juce::String lbl = fHz < 1000.0 ? juce::String (juce::roundToInt (fHz))
                                                      : (juce::String (juce::roundToInt (fHz / 1000.0)) + "k");
                g.setColour (colour::textDim);
                if (fHz == 20.0)
                    g.drawText (lbl, map.rect (lx, 282.0f, 28.0f, 14.0f), juce::Justification::centredLeft, false);
                else if (fHz == 20000.0)
                    g.drawText (lbl, map.rect (lx - 28.0f, 282.0f, 28.0f, 14.0f), juce::Justification::centredRight, false);
                else
                    g.drawText (lbl, map.rect (lx - 18.0f, 282.0f, 36.0f, 14.0f), juce::Justification::centred, false);
            }
        }
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.4f * s, 7.5f, 20.0f), Weight::medium));
        g.drawText ("dB", map.rect (26.0f, 282.0f, 22.0f, 14.0f), juce::Justification::centredRight, false);

        // Optional genuine insert output spectrum (ONLY drawn when real sample tap data is present)
        if (insertSpectrumValid)
        {
            juce::Path specStroke;
            for (int i = 0; i < spectrumBins; ++i)
            {
                const float x = map.px (54.0f + 429.0f * static_cast<float> (i) / static_cast<float> (spectrumBins - 1));
                const float normY = std::clamp ((spectrumDb[static_cast<size_t> (i)] + 90.0f) / 96.0f, 0.0f, 1.0f);
                const float y = map.py (281.0f - 85.0f * normY);
                if (i == 0)
                    specStroke.startNewSubPath (x, y);
                else
                    specStroke.lineTo (x, y);
            }
            juce::Path specFill = specStroke;
            specFill.lineTo (map.px (483.0f), map.py (281.0f));
            specFill.lineTo (map.px (54.0f), map.py (281.0f));
            specFill.closeSubPath();

            juce::ColourGradient sg (cy.withAlpha (0.18f), map.px (54.0f), map.py (196.0f),
                                     cy.withAlpha (0.012f), map.px (54.0f), map.py (281.0f), false);
            sg.addColour (0.5, cy.withAlpha (0.07f));
            g.setGradientFill (sg);
            g.fillPath (specFill);

            g.setColour (cy.withAlpha (0.62f));
            g.strokePath (specStroke, juce::PathStrokeType (std::max (0.8f, 1.18f * s),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
        }

        // Dashed vertical passband boundaries
        const float dashes[2] { 2.0f * s, 4.0f * s };
        g.setColour (acc.withAlpha (0.60f));
        for (const float bx : { bx1, bx2 })
        {
            juce::Path edge, dashed;
            edge.startNewSubPath (map.px (bx), map.py (180.0f));
            edge.lineTo (map.px (bx), map.py (281.0f));
            juce::PathStrokeType (std::max (0.8f, 1.0f * s)).createDashedStroke (dashed, edge, dashes, 2);
            g.fillPath (dashed);
        }

        // Cached linear tone curve & read-only bell marker
        g.setColour (acc);
        g.strokePath (cachedToneCurve, juce::PathStrokeType (std::max (1.5f, 2.6f * s),
                                                             juce::PathStrokeType::curved,
                                                             juce::PathStrokeType::rounded));

        const float mr = 4.3f * s;
        g.setColour (colour::canvas);
        g.fillEllipse (cachedBellPoint.x - mr, cachedBellPoint.y - mr, mr * 2.0f, mr * 2.0f);
        g.setColour (acc);
        g.drawEllipse (cachedBellPoint.x - mr, cachedBellPoint.y - mr, mr * 2.0f, mr * 2.0f, std::max (1.2f, 2.0f * s));
    }

    void MrBossView::paintTransferCard (juce::Graphics& g) const
    {
        const float s = map.s;
        const bool compact = isCompact();
        const auto hair = hairlineCol();
        const auto stroke = strokeCol();
        const auto surf = surfaceCol();
        const auto acc = activeAccentCol();

        // Card metal frame (511, 141, 194, 167, rx=10)
        const auto card = map.rectF (511.0f, 141.0f, 194.0f, 167.0f);
        const float cardRad = std::clamp (10.0f * s, 5.0f, 18.0f);
        {
            juce::ColourGradient cg (colour::raised.interpolatedWith (colour::text, 0.05f), card.getX(), card.getY(),
                                     colour::raised.interpolatedWith (colour::canvas, 0.12f), card.getX(), card.getBottom(), false);
            cg.addColour (0.5, colour::raised);
            g.setGradientFill (cg);
            g.fillRoundedRectangle (card, cardRad);
            g.setColour (hair);
            g.drawRoundedRectangle (card, cardRad, std::max (0.8f, 1.0f * s));
        }

        // Header & Drive % readout
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 13.0f : 12.1f) * s, 8.0f, 24.0f), Weight::semibold));
        g.drawText ("TRANSFER", map.rect (524.0f, 148.0f, 108.0f, 20.0f), juce::Justification::centredLeft, false);

        g.setColour (readableCol (acc, colour::raised));
        g.setFont (monoFont (std::clamp (13.0f * s, 8.5f, 24.0f)));
        g.drawText (formatParamValue (mb::driveIndex, param (mb::driveIndex)),
                    map.rect (630.0f, 148.0f, 62.0f, 20.0f), juce::Justification::centredRight, false);

        // Plot well (523, 174, 170, 123, rx=6)
        const auto plot = map.rectF (523.0f, 174.0f, 170.0f, 123.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, std::clamp (6.0f * s, 3.0f, 12.0f));
        g.setColour (hair);
        g.drawRoundedRectangle (plot, std::clamp (6.0f * s, 3.0f, 12.0f), std::max (0.8f, 1.0f * s));

        // 4x4 grid (531..685, 181..290)
        for (int j = 0; j <= 4; ++j)
        {
            const float gx = 531.0f + 38.5f * static_cast<float> (j);
            const float gy = 181.0f + 27.25f * static_cast<float> (j);
            g.setColour (j == 2 ? hair : surf);
            g.drawLine (map.px (gx), map.py (181.0f), map.px (gx), map.py (290.0f), std::max (0.7f, 1.0f * s));
            g.drawLine (map.px (531.0f), map.py (gy), map.px (685.0f), map.py (gy), std::max (0.7f, 1.0f * s));
        }

        // Dashed 1:1 unity guide
        {
            juce::Path diag, dashed;
            diag.startNewSubPath (map.px (531.0f), map.py (290.0f));
            diag.lineTo (map.px (685.0f), map.py (181.0f));
            const float dashes[2] { 4.0f * s, 4.0f * s };
            juce::PathStrokeType (std::max (0.9f, 1.3f * s)).createDashedStroke (dashed, diag, dashes, 2);
            g.setColour (stroke);
            g.fillPath (dashed);
        }

        // Cached normalized shaper transfer curve
        g.setColour (acc);
        g.strokePath (cachedTransferCurve, juce::PathStrokeType (std::max (1.4f, 2.3f * s),
                                                                 juce::PathStrokeType::curved,
                                                                 juce::PathStrokeType::rounded));
    }

    void MrBossView::paintHarmonicsCard (juce::Graphics& g) const
    {
        const float s = map.s;
        const bool compact = isCompact();
        const auto hair = hairlineCol();
        const auto stroke = strokeCol();
        const auto surf = surfaceCol();
        const auto acc = activeAccentCol();
        const auto cy = cyanCol();
        const auto gold = goldCol();

        // Card metal frame (713, 141, 235, 167, rx=10)
        const auto card = map.rectF (713.0f, 141.0f, 235.0f, 167.0f);
        const float cardRad = std::clamp (10.0f * s, 5.0f, 18.0f);
        {
            juce::ColourGradient cg (colour::raised.interpolatedWith (colour::text, 0.05f), card.getX(), card.getY(),
                                     colour::raised.interpolatedWith (colour::canvas, 0.12f), card.getX(), card.getBottom(), false);
            cg.addColour (0.5, colour::raised);
            g.setGradientFill (cg);
            g.fillRoundedRectangle (card, cardRad);
            g.setColour (hair);
            g.drawRoundedRectangle (card, cardRad, std::max (0.8f, 1.0f * s));
        }

        // Title
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 13.0f : 12.1f) * s, 8.0f, 24.0f), Weight::semibold));
        g.drawText ("HARMONICS", map.rect (726.0f, 148.0f, 120.0f, 20.0f), juce::Justification::centredLeft, false);

        // Local view switch pill (855, 147, 81, 22, rx=5)
        const auto sw = map.rectF (855.0f, 147.0f, 81.0f, 22.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (sw, std::clamp (5.0f * s, 3.0f, 9.0f));
        g.setColour (stroke);
        g.drawRoundedRectangle (sw, std::clamp (5.0f * s, 3.0f, 9.0f), std::max (0.8f, 1.0f * s));

        const auto activeTab = map.rectF (857.0f + (showHarmonicBars ? 39.0f : 0.0f), 149.0f, 38.0f, 18.0f);
        g.setColour (colour::control);
        g.fillRoundedRectangle (activeTab, std::clamp (4.0f * s, 2.0f, 7.0f));
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (activeTab, std::clamp (4.0f * s, 2.0f, 7.0f), std::max (0.7f, 1.0f * s));

        // Sine icon (left tab)
        {
            juce::Path sineIcon;
            for (int k = 0; k <= 24; ++k)
            {
                const float u = static_cast<float> (k) / 24.0f;
                const float x = map.px (865.0f + 22.0f * u);
                const float y = map.py (158.0f - 5.0f * std::sin (static_cast<float> (kTwoPi * static_cast<double> (u))));
                if (k == 0)
                    sineIcon.startNewSubPath (x, y);
                else
                    sineIcon.lineTo (x, y);
            }
            g.setColour (showHarmonicBars ? colour::textDim : acc);
            g.strokePath (sineIcon, juce::PathStrokeType (std::max (1.1f, 1.65f * s),
                                                          juce::PathStrokeType::curved,
                                                          juce::PathStrokeType::rounded));
        }

        // Bars icon (right tab)
        g.setColour (showHarmonicBars ? acc : colour::textDim);
        for (int j = 0; j < 5; ++j)
        {
            const float bx = map.px (906.0f + static_cast<float> (j) * 4.4f);
            g.drawLine (bx, map.py (163.0f), bx, map.py (152.0f + 2.0f * static_cast<float> (j)), std::max (1.3f, 2.3f * s));
        }

        // Plot well (725, 174, 211, 123, rx=6)
        const auto plot = map.rectF (725.0f, 174.0f, 211.0f, 123.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, std::clamp (6.0f * s, 3.0f, 12.0f));
        g.setColour (hair);
        g.drawRoundedRectangle (plot, std::clamp (6.0f * s, 3.0f, 12.0f), std::max (0.8f, 1.0f * s));

        if (! showHarmonicBars)
        {
            for (int j = 0; j < 7; ++j)
            {
                const float gx = 734.0f + 193.0f * static_cast<float> (j) / 6.0f;
                g.setColour (surf);
                g.drawLine (map.px (gx), map.py (180.0f), map.px (gx), map.py (290.0f), std::max (0.7f, 1.0f * s));
            }
            g.setColour (hair);
            g.drawLine (map.px (734.0f), map.py (235.5f), map.px (927.0f), map.py (235.5f), std::max (0.7f, 1.0f * s));

            // Dashed clean reference sine
            {
                juce::Path dashed;
                const float dashes[2] { 3.0f * s, 4.0f * s };
                juce::PathStrokeType (std::max (0.8f, 1.2f * s)).createDashedStroke (dashed, cachedRefSine, dashes, 2);
                g.setColour (stroke);
                g.fillPath (dashed);
            }

            // Solid shaped 0.7-peak sine
            g.setColour (acc);
            g.strokePath (cachedShapedWave, juce::PathStrokeType (std::max (1.4f, 2.3f * s),
                                                                  juce::PathStrokeType::curved,
                                                                  juce::PathStrokeType::rounded));
        }
        else
        {
            g.setFont (font (std::clamp (10.5f * s, 7.5f, 20.0f), Weight::medium));
            for (int k = 0; k < 4; ++k)
            {
                const float gy = 186.0f + 29.0f * static_cast<float> (k);
                g.setColour (hair);
                g.drawLine (map.px (759.0f), map.py (gy), map.px (928.0f), map.py (gy), std::max (0.7f, 1.0f * s));
                g.setColour (colour::textDim);
                const juce::String lbl = (k == 0) ? juce::String ("0") : (minusChar() + juce::String (k * 20));
                g.drawText (lbl, map.rect (727.0f, gy - 7.0f, 26.0f, 14.0f), juce::Justification::centredRight, false);
            }

            g.setFont (font (std::clamp (10.2f * s, 7.5f, 19.0f), Weight::medium));
            for (int j = 0; j < 10; ++j)
            {
                const float relDb = cachedHarmonicsDb[static_cast<size_t> (j)];
                const float frac = std::clamp ((60.0f + relDb) / 60.0f, 0.0f, 1.0f);
                const float h = 87.0f * frac;
                const float bx = 762.0f + 16.6f * static_cast<float> (j);
                const auto barCol = (j == 0) ? gold : ((j % 2 == 1) ? cy : acc);
                if (h > 0.4f)
                {
                    g.setColour (barCol);
                    g.fillRoundedRectangle (map.rectF (bx, 273.0f - h, 10.0f, h), std::clamp (2.0f * s, 1.0f, 4.0f));
                }
                g.setColour (colour::textDim);
                g.drawText (juce::String (j + 1), map.rect (bx - 3.0f, 278.0f, 16.0f, 14.0f), juce::Justification::centred, false);
            }
        }
    }

    void MrBossView::paintControlsCard (juce::Graphics& g) const
    {
        const float s = map.s;
        const auto hair = hairlineCol();
        const auto acc = activeAccentCol();
        const auto cy = cyanCol();

        // Controls card metal frame (12, 316, 936, 140, rx=11)
        const auto card = map.rectF (12.0f, 316.0f, 936.0f, 140.0f);
        const float cardRad = std::clamp (11.0f * s, 5.0f, 20.0f);
        {
            juce::ColourGradient cg (colour::raised.interpolatedWith (colour::text, 0.05f), card.getX(), card.getY(),
                                     colour::raised.interpolatedWith (colour::canvas, 0.12f), card.getX(), card.getBottom(), false);
            cg.addColour (0.5, colour::raised);
            g.setGradientFill (cg);
            g.fillRoundedRectangle (card, cardRad);
            g.setColour (hair);
            g.drawRoundedRectangle (card, cardRad, std::max (0.8f, 1.0f * s));
        }

        // Divider between dials and Oversampling / Meters (x=738)
        g.setColour (hair);
        g.drawLine (map.px (738.0f), map.py (330.0f), map.px (738.0f), map.py (442.0f), std::max (0.8f, 1.0f * s));

        // Oversampling heading + 1x | 4x segmented switch
        g.setColour (colour::text);
        g.setFont (font (std::clamp (13.2f * s, 8.5f, 26.0f), Weight::semibold));
        g.drawText ("Oversampling", map.rect (755.0f, 324.0f, 176.0f, 18.0f), juce::Justification::centred, false);

        const auto osTrack = map.rectF (755.0f, 345.0f, 176.0f, 31.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (osTrack, std::clamp (6.0f * s, 3.0f, 11.0f));
        g.setColour (hair);
        g.drawRoundedRectangle (osTrack, std::clamp (6.0f * s, 3.0f, 11.0f), std::max (0.8f, 1.0f * s));

        const bool os4 = param (mb::oversample4xIndex) >= 0.5f;
        const auto osThumb = map.rectF (758.0f + (os4 ? 85.0f : 0.0f), 348.0f, 85.0f, 25.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (osThumb, std::clamp (4.0f * s, 2.0f, 8.0f));

        g.setFont (font (std::clamp (14.2f * s, 9.0f, 28.0f), Weight::semibold));
        g.setColour (! os4 ? onAccentInk() : colour::textDim);
        g.drawText ("1" + timesChar(), map.rect (758.0f, 348.0f, 85.0f, 25.0f), juce::Justification::centred, false);
        g.setColour (os4 ? onAccentInk() : colour::textDim);
        g.drawText ("4" + timesChar(), map.rect (843.0f, 348.0f, 85.0f, 25.0f), juce::Justification::centred, false);

        // Genuine IN & OUT 20-segment peak meters
        const std::array<float, 2> peaks { inPeakLinear, outPeakLinear };
        for (int j = 0; j < 2; ++j)
        {
            const float my = 399.0f + 28.0f * static_cast<float> (j);
            const float pk = peaks[static_cast<size_t> (j)];
            const float pkDb = linearToDb (pk);
            const float barFrac = std::clamp ((pkDb + 54.0f) / 60.0f, 0.0f, 1.0f);
            const float fillW = 97.0f * barFrac;

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.1f * s, 7.5f, 22.0f), Weight::semibold));
            g.drawText (j == 0 ? "IN" : "OUT", map.rect (751.0f, my - 7.0f, 29.0f, 15.0f), juce::Justification::centredLeft, false);

            const auto track = map.rectF (783.0f, my - 4.0f, 97.0f, 9.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (track, std::clamp (2.0f * s, 1.0f, 4.0f));
            g.setColour (hair);
            g.drawRoundedRectangle (track, std::clamp (2.0f * s, 1.0f, 4.0f), std::max (0.7f, 1.0f * s));

            if (fillW > 0.5f)
            {
                g.setColour (j == 0 ? cy : acc);
                g.fillRoundedRectangle (map.rectF (783.0f, my - 4.0f, fillW, 9.0f), std::clamp (2.0f * s, 1.0f, 4.0f));
            }

            // 20-segment notches
            g.setColour (colour::canvas);
            for (int k = 1; k < 20; ++k)
            {
                const float gx = map.px (783.0f + static_cast<float> (k) * 4.85f);
                g.drawLine (gx, map.py (my - 4.0f), gx, map.py (my + 5.0f), std::max (0.6f, 0.85f * s));
            }

            // 0 dBFS reference tick (x=870.3)
            g.setColour (colour::danger);
            g.drawLine (map.px (870.3f), map.py (my - 6.0f), map.px (870.3f), map.py (my + 7.0f), std::max (0.9f, 1.2f * s));

            // Peak dBFS readout
            g.setColour (pk > 1.0f ? colour::danger : colour::text);
            g.setFont (monoFont (std::clamp (12.1f * s, 8.0f, 24.0f)));
            g.drawText (formatMeterDb (pkDb), map.rect (884.0f, my - 8.0f, 52.0f, 17.0f), juce::Justification::centredRight, false);
        }
    }

    void MrBossView::paintFooter (juce::Graphics& g) const
    {
        const float s = map.s;
        const bool compact = isCompact();
        const auto hair = hairlineCol();
        const auto stroke = strokeCol();

        // Top hairline (12, 464 -> 948, 464)
        g.setColour (hair);
        g.drawLine (map.px (12.0f), map.py (464.0f), map.px (948.0f), map.py (464.0f), std::max (0.8f, 1.0f * s));

        // Controls - 6 pill (12, 471, 129, 30, rx=6)
        const bool drawerOpen = isControlsDrawerOpen();
        const auto ctrlPill = map.rectF (12.0f, 471.0f, 129.0f, 30.0f);
        g.setColour (drawerOpen ? colour::accent : colour::control);
        g.fillRoundedRectangle (ctrlPill, std::clamp (6.0f * s, 3.0f, 11.0f));
        g.setColour (drawerOpen ? colour::accent : stroke);
        g.drawRoundedRectangle (ctrlPill, std::clamp (6.0f * s, 3.0f, 11.0f), std::max (0.8f, 1.0f * s));

        const auto ctrlInk = drawerOpen ? onAccentInk() : colour::text;
        const auto ctrlIconInk = drawerOpen ? onAccentInk() : colour::textDim;
        drawIconListDetails (g, map.rectF (21.0f, 478.0f, 16.0f, 16.0f), ctrlIconInk, 1.8f);
        g.setColour (ctrlInk);
        g.setFont (font (std::clamp ((compact ? 14.2f : 12.8f) * s, 8.5f, 25.0f), Weight::semibold));
        g.drawFittedText ("Controls " + dotChar() + " 6", map.rect (42.0f, 471.0f, 94.0f, 30.0f),
                          juce::Justification::centredLeft, 1, 0.78f);

        // Divider (x=152)
        g.setColour (hair);
        g.drawLine (map.px (152.0f), map.py (477.0f), map.px (152.0f), map.py (495.0f), std::max (0.8f, 1.0f * s));

        // Init | Save | Delete
        g.setFont (font (std::clamp ((compact ? 15.0f : 13.0f) * s, 8.5f, 26.0f), Weight::semibold));
        g.setColour (colour::text);
        g.drawText ("Init", map.rect (157.0f, 471.0f, 45.0f, 30.0f), juce::Justification::centred, false);

        drawIconSave (g, map.rectF (215.5f, 478.5f, 15.0f, 15.0f), colour::textDim, 1.8f);
        g.setColour (colour::text);
        g.drawText ("Save", map.rect (236.0f, 471.0f, 46.0f, 30.0f), juce::Justification::centredLeft, false);

        const bool canDel = canDeleteCurrentPreset();
        g.setColour (canDel ? colour::text : colour::raised.interpolatedWith (colour::text, 0.48f));
        g.drawText ("Delete", map.rect (287.0f, 471.0f, 70.0f, 30.0f), juce::Justification::centred, false);

        // Divider (x=362)
        g.setColour (hair);
        g.drawLine (map.px (362.0f), map.py (477.0f), map.px (362.0f), map.py (495.0f), std::max (0.8f, 1.0f * s));

        // Channel label (Master / Ch N)
        drawIconWaveformBars (g, map.rectF (378.0f, 478.0f, 16.0f, 16.0f), colour::accent, 1.8f);
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp ((compact ? 14.0f : 12.8f) * s, 8.5f, 25.0f), Weight::medium));
        g.drawText (currentChannelLabel(), map.rect (400.0f, 471.0f, 62.0f, 30.0f), juce::Justification::centredLeft, true);

        // Help button
        const bool helpOpen = isHelpOverlayOpen();
        drawIconInfoCircle (g, map.rectF (470.0f, 478.0f, 16.0f, 16.0f), helpOpen ? colour::accent : colour::textDim, 1.8f);
        g.setColour (helpOpen ? readableCol (colour::accent, colour::panel) : colour::text);
        g.setFont (font (std::clamp ((compact ? 14.5f : 13.0f) * s, 8.5f, 26.0f), Weight::semibold));
        g.drawText ("Help", map.rect (490.0f, 471.0f, 45.0f, 30.0f), juce::Justification::centredLeft, false);

        // Latency / Bypass status & Color family label (hidden in compact <70% to avoid crowding)
        if (! compact)
        {
            const bool os4 = param (mb::oversample4xIndex) >= 0.5f;
            int latSamples = reportedLatencySamples (os4);
            if (const auto* fx = studio.player().builtInEffect (effectId))
                latSamples = fx->latencySamples();

            const juce::String latText = bypassed
                                             ? juce::String ("Bypassed")
                                             : ((os4 ? "4" : "1") + timesChar() + " " + dotChar() + " "
                                                + juce::String (latSamples) + " samples");
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp (12.0f * s, 8.0f, 24.0f)));
            g.drawText (latText, map.rect (544.0f, 471.0f, 144.0f, 30.0f), juce::Justification::centredRight, true);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.5f * s, 8.5f, 24.0f), Weight::semibold));
            g.drawText (PluginChrome::familyLabel (dsp::EffectType::mrBoss),
                        map.rect (704.0f, 471.0f, 76.0f, 30.0f), juce::Justification::centredRight, false);
        }

        // Divider (x=793)
        g.setColour (hair);
        g.drawLine (map.px (793.0f), map.py (477.0f), map.px (793.0f), map.py (495.0f), std::max (0.8f, 1.0f * s));

        // Zoom menu readout
        tabler::draw (g, tabler::Icon::zoomIn, map.rectF (806.5f, 477.5f, 17.0f, 17.0f), colour::textDim, 1.8f);
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((compact ? 15.0f : 13.0f) * s, 8.5f, 26.0f), Weight::semibold));
        const int zoomPct = juce::roundToInt (currentScale() * 100.0f);
        g.drawText (juce::String (zoomPct) + "%", map.rect (829.0f, 471.0f, 46.0f, 30.0f), juce::Justification::centredLeft, false);
        drawIconChevronDown (g, map.rectF (877.0f, 479.0f, 14.0f, 14.0f), colour::textDim, 1.8f);
    }

    void MrBossView::paint (juce::Graphics& g)
    {
        rebuildCurveCacheIfNeeded();

        g.fillAll (colour::canvas);
        paintChassisAndHeader (g);
        paintMidResponseCard (g);
        paintTransferCard (g);
        paintHarmonicsCard (g);
        paintControlsCard (g);
        paintFooter (g);
    }

    void MrBossView::paintOverChildren (juce::Graphics& g)
    {
        if (! draggingScale)
            return;
        const auto badge = juce::Rectangle<float> (static_cast<float> (getWidth()) - 84.0f,
                                                   static_cast<float> (getHeight()) - 34.0f,
                                                   56.0f, 20.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (badge, ui::size::radiusSmall);
        g.setColour (onAccentInk());
        g.setFont (monoFont (10.0f));
        g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                    badge.toNearestInt(), juce::Justification::centred, false);
    }
}
