#include "MrToneEqView.h"

#include "EffectEditor.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ThemeManager.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>
#include <numeric>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr double kPi = std::numbers::pi;
        constexpr double kTau = 2.0 * std::numbers::pi;

        // Logical plot geometry (960 x 560 artboard)
        constexpr float kPlotLeft = 58.0f;
        constexpr float kPlotTop = 120.0f;
        constexpr float kPlotWidth = 798.0f;
        constexpr float kPlotHeight = 194.0f;
        constexpr float kPlotRight = kPlotLeft + kPlotWidth;
        constexpr float kPlotBottom = kPlotTop + kPlotHeight;
        constexpr float kPlotZeroY = 217.0f;
        constexpr float kPlotHalfH = 97.0f;

        // Visual knob order: Low Gain (0), Low Freq (1), In Drive (4), Output (5), High Freq (2), High Gain (3)
        constexpr std::array<int, MrToneEqView::numParams> kVisualOrder {{ 0, 1, 4, 5, 2, 3 }};
        constexpr std::array<float, MrToneEqView::numParams> kDialCenterX {{ 95.0f, 247.0f, 713.0f, 865.0f, 403.0f, 557.0f }};
        constexpr float kDialCenterY = 441.0f;

        constexpr std::array<const char*, MrToneEqView::numParams> kParamIds {{
            "lowGain", "lowFreq", "highFreq", "highGain", "input", "output"
        }};
        constexpr std::array<const char*, MrToneEqView::numParams> kParamUiLabels {{
            "Low Gain", "Low Freq", "High Freq", "High Gain", "In Drive", "Output"
        }};
        constexpr std::array<float, MrToneEqView::numParams> kParamMins {{ -16.0f, 50.0f, 3000.0f, -16.0f, -18.0f, -18.0f }};
        constexpr std::array<float, MrToneEqView::numParams> kParamMaxs {{  16.0f, 400.0f, 10000.0f, 16.0f,  18.0f,  18.0f }};
        constexpr std::array<float, MrToneEqView::numParams> kParamDefaults {{ 0.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f }};
        constexpr std::array<double, MrToneEqView::numParams> kParamSteps {{ 0.1, 1.0, 10.0, 0.1, 0.1, 0.1 }};
        constexpr std::array<bool, MrToneEqView::numParams> kParamLog {{ false, true, true, false, false, false }};

        [[nodiscard]] juce::String utf8Minus() { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8PlusMinus() { return juce::String::fromUTF8 ("\xC2\xB1"); }
        [[nodiscard]] juce::String utf8Middot() { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8Infinity() { return juce::String::fromUTF8 ("\xE2\x88\x9E"); }

        [[nodiscard]] double srgbChannelLinear (double c) noexcept
        {
            return c <= 0.04045 ? (c / 12.92) : std::pow ((c + 0.055) / 1.055, 2.4);
        }

        [[nodiscard]] double relativeLuminance (juce::Colour c) noexcept
        {
            return 0.2126 * srgbChannelLinear (static_cast<double> (c.getFloatRed()))
                 + 0.7152 * srgbChannelLinear (static_cast<double> (c.getFloatGreen()))
                 + 0.0722 * srgbChannelLinear (static_cast<double> (c.getFloatBlue()));
        }

        [[nodiscard]] double contrastRatio (juce::Colour a, juce::Colour b) noexcept
        {
            const double la = relativeLuminance (a);
            const double lb = relativeLuminance (b);
            const double hi = std::max (la, lb);
            const double lo = std::min (la, lb);
            return (hi + 0.05) / (lo + 0.05);
        }

        [[nodiscard]] juce::Colour ensureContrastAgainst (juce::Colour fg, juce::Colour bg, double minRatio) noexcept
        {
            if (contrastRatio (fg, bg) >= minRatio)
                return fg;
            const bool bgIsDark = relativeLuminance (bg) < 0.22;
            juce::Colour candidate = fg;
            for (int step = 1; step <= 12; ++step)
            {
                const float amt = static_cast<float> (step) * 0.08f;
                candidate = bgIsDark ? fg.brighter (amt) : fg.darker (amt);
                if (contrastRatio (candidate, bg) >= minRatio)
                    return candidate;
            }
            return bgIsDark ? colour::text : colour::text;
        }

        [[nodiscard]] double paramToNorm (int index, double value) noexcept
        {
            const auto i = static_cast<size_t> (std::clamp (index, 0, MrToneEqView::numParams - 1));
            const double lo = kParamMins[i];
            const double hi = kParamMaxs[i];
            const double clamped = std::clamp (value, lo, hi);
            if (kParamLog[i] && lo > 0.0)
                return std::log (clamped / lo) / std::log (hi / lo);
            return (clamped - lo) / (hi - lo);
        }

        [[nodiscard]] double normToParam (int index, double norm) noexcept
        {
            const auto i = static_cast<size_t> (std::clamp (index, 0, MrToneEqView::numParams - 1));
            const double lo = kParamMins[i];
            const double hi = kParamMaxs[i];
            const double t = std::clamp (norm, 0.0, 1.0);
            if (kParamLog[i] && lo > 0.0)
                return lo * std::pow (hi / lo, t);
            return lo + t * (hi - lo);
        }

        [[nodiscard]] float linearToDbfs (float lin) noexcept
        {
            return 20.0f * std::log10 (std::max (lin, 1.0e-7f));
        }

        [[nodiscard]] juce::Point<float> polarPoint (float cx, float cy, float r, float degFromTop) noexcept
        {
            const float rad = degFromTop * static_cast<float> (kPi / 180.0);
            return { cx + r * std::sin (rad), cy - r * std::cos (rad) };
        }

        void drawChevronDown (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            juce::Path p;
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            const float hw = std::clamp (std::min (box.getWidth(), box.getHeight()) * 0.28f, 2.2f, 6.5f);
            const float hh = hw * 0.55f;
            p.startNewSubPath (cx - hw, cy - hh * 0.8f);
            p.lineTo (cx, cy + hh);
            p.lineTo (cx + hw, cy - hh * 0.8f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawInfoCircleIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float r = std::min (box.getWidth(), box.getHeight()) * 0.44f;
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            g.setColour (col);
            g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, strokeW);
            g.fillEllipse (cx - strokeW * 0.55f, cy - r * 0.46f, strokeW * 1.1f, strokeW * 1.1f);
            g.drawLine (cx, cy - r * 0.10f, cx, cy + r * 0.45f, strokeW);
        }

        void drawFloppySaveIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getCentreX() - 12.0f * s;
            const float oy = box.getCentreY() - 12.0f * s;
            juce::Path p;
            p.startNewSubPath (ox + 5.0f * s, oy + 3.0f * s);
            p.lineTo (ox + 17.0f * s, oy + 3.0f * s);
            p.lineTo (ox + 21.0f * s, oy + 7.0f * s);
            p.lineTo (ox + 21.0f * s, oy + 19.0f * s);
            p.quadraticTo (ox + 21.0f * s, oy + 21.0f * s, ox + 19.0f * s, oy + 21.0f * s);
            p.lineTo (ox + 5.0f * s, oy + 21.0f * s);
            p.quadraticTo (ox + 3.0f * s, oy + 21.0f * s, ox + 3.0f * s, oy + 19.0f * s);
            p.lineTo (ox + 3.0f * s, oy + 5.0f * s);
            p.quadraticTo (ox + 3.0f * s, oy + 3.0f * s, ox + 5.0f * s, oy + 3.0f * s);
            p.startNewSubPath (ox + 8.0f * s, oy + 3.0f * s);
            p.lineTo (ox + 8.0f * s, oy + 9.0f * s);
            p.lineTo (ox + 16.0f * s, oy + 9.0f * s);
            p.lineTo (ox + 16.0f * s, oy + 3.0f * s);
            p.startNewSubPath (ox + 7.0f * s, oy + 21.0f * s);
            p.lineTo (ox + 7.0f * s, oy + 13.0f * s);
            p.lineTo (ox + 17.0f * s, oy + 13.0f * s);
            p.lineTo (ox + 17.0f * s, oy + 21.0f * s);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawListDetailsIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col, float strokeW)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getCentreX() - 12.0f * s;
            const float oy = box.getCentreY() - 12.0f * s;
            g.setColour (col);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 4.0f * s, 6.0f * s, 6.0f * s, 1.2f * s, strokeW);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 14.0f * s, 6.0f * s, 6.0f * s, 1.2f * s, strokeW);
            g.drawLine (ox + 13.0f * s, oy + 5.5f * s, ox + 21.0f * s, oy + 5.5f * s, strokeW);
            g.drawLine (ox + 13.0f * s, oy + 9.5f * s, ox + 18.0f * s, oy + 9.5f * s, strokeW);
            g.drawLine (ox + 13.0f * s, oy + 15.5f * s, ox + 21.0f * s, oy + 15.5f * s, strokeW);
            g.drawLine (ox + 13.0f * s, oy + 19.5f * s, ox + 18.0f * s, oy + 19.5f * s, strokeW);
        }

        void drawCurvedUndoRedoIcon (juce::Graphics& g, juce::Rectangle<float> box, bool isRedo, juce::Colour col, float strokeW)
        {
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            const float s = std::min (box.getWidth(), box.getHeight()) / 22.0f;
            const float dir = isRedo ? -1.0f : 1.0f;
            juce::Path p;
            p.startNewSubPath (cx - 7.0f * s * dir, cy - 2.0f * s);
            p.lineTo (cx - 1.5f * s * dir, cy - 7.5f * s);
            p.startNewSubPath (cx - 7.0f * s * dir, cy - 2.0f * s);
            p.lineTo (cx - 1.5f * s * dir, cy + 3.5f * s);
            p.startNewSubPath (cx - 7.0f * s * dir, cy - 2.0f * s);
            p.lineTo (cx + 1.5f * s * dir, cy - 2.0f * s);
            p.quadraticTo (cx + 8.5f * s * dir, cy - 2.0f * s, cx + 8.5f * s * dir, cy + 5.5f * s);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        void drawFocusRing (juce::Graphics& g, juce::Rectangle<float> bounds, float radius)
        {
            g.setColour (colour::accent);
            g.drawRoundedRectangle (bounds.reduced (0.8f), radius, 1.8f);
        }

        [[nodiscard]] bool paramsMatchArray (const std::array<float, MrToneEqView::numParams>& a,
                                             const std::array<float, MrToneEqView::numParams>& b) noexcept
        {
            for (size_t i = 0; i < a.size(); ++i)
                if (std::abs (a[i] - b[i]) > 1.0e-3f)
                    return false;
            return true;
        }
    }

    // =========================================================================
    // Static scale persistence & pure DSP/coordinate/formatting/FFT helpers
    // =========================================================================
    float MrToneEqView::loadDefaultScale()
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        const auto saved = settings.getDoubleValue (setup::key::mrToneDefaultScale, defaultScale);
        return clampScale (static_cast<float> (saved));
    }

    void MrToneEqView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        settings.setValue (setup::key::mrToneDefaultScale, static_cast<double> (clampScale (scale)));
        settings.saveIfNeeded();
    }

    void MrToneEqView::resetDefaultScale()
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        settings.removeValue (setup::key::mrToneDefaultScale);
        settings.saveIfNeeded();
    }

    float MrToneEqView::freqToLogicalX (double freqHz) noexcept
    {
        const double f = std::clamp (freqHz, 20.0, 20000.0);
        return static_cast<float> (static_cast<double> (kPlotLeft)
                                   + static_cast<double> (kPlotWidth) * std::log10 (f / 20.0) / 3.0);
    }

    double MrToneEqView::logicalXToFreq (float logicalX) noexcept
    {
        const double t = std::clamp ((static_cast<double> (logicalX) - static_cast<double> (kPlotLeft))
                                         / static_cast<double> (kPlotWidth),
                                     0.0, 1.0);
        return 20.0 * std::pow (1000.0, t);
    }

    float MrToneEqView::gainToLogicalY (double gainDb, int rangeDb) noexcept
    {
        const double r = static_cast<double> (std::max (1, rangeDb));
        return static_cast<float> (static_cast<double> (kPlotZeroY) - static_cast<double> (kPlotHalfH) * gainDb / r);
    }

    double MrToneEqView::logicalYToGain (float logicalY, int rangeDb) noexcept
    {
        const double r = static_cast<double> (std::max (1, rangeDb));
        return (static_cast<double> (kPlotZeroY) - static_cast<double> (logicalY)) * r / static_cast<double> (kPlotHalfH);
    }

    double MrToneEqView::solveShelfGainForTargetCombined (int shelfIndex,
                                                          double targetFreqHz,
                                                          double targetCombinedDb,
                                                          const std::array<float, numParams>& params) noexcept
    {
        const bool isHigh = (shelfIndex == 1);
        const double otherShelfDb = isHigh
            ? dsp::mrToneEq::shelfMagnitudeDb (targetFreqHz, params[dsp::mrToneEq::lowFreqIndex], params[dsp::mrToneEq::lowGainIndex], 6000.0, 0.0)
            : dsp::mrToneEq::shelfMagnitudeDb (targetFreqHz, 100.0, 0.0, params[dsp::mrToneEq::highFreqIndex], params[dsp::mrToneEq::highGainIndex]);
        const double solved = 2.0 * (targetCombinedDb - otherShelfDb);
        return std::clamp (solved, -16.0, 16.0);
    }

    juce::Point<float> MrToneEqView::shelfHandleLogicalPos (int shelfIndex,
                                                            const std::array<float, numParams>& params,
                                                            int rangeDb) noexcept
    {
        const bool isHigh = (shelfIndex == 1);
        const double f = isHigh ? static_cast<double> (params[dsp::mrToneEq::highFreqIndex])
                                : static_cast<double> (params[dsp::mrToneEq::lowFreqIndex]);
        const double combined = dsp::mrToneEq::shelfMagnitudeDb (f,
                                                                 params[dsp::mrToneEq::lowFreqIndex],
                                                                 params[dsp::mrToneEq::lowGainIndex],
                                                                 params[dsp::mrToneEq::highFreqIndex],
                                                                 params[dsp::mrToneEq::highGainIndex]);
        return { freqToLogicalX (f), gainToLogicalY (combined, rangeDb) };
    }

    double MrToneEqView::snapParamStep (int paramIndex, double value) noexcept
    {
        const auto i = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        const double step = kParamSteps[i];
        const double snapped = std::round (value / step) * step;
        const double rounded = std::round (snapped * 100.0) / 100.0;
        return std::clamp (rounded, static_cast<double> (kParamMins[i]), static_cast<double> (kParamMaxs[i]));
    }

    juce::String MrToneEqView::formatFrequency (double hz)
    {
        if (hz >= 1000.0)
            return juce::String (hz / 1000.0, 2) + " kHz";
        return juce::String (juce::roundToInt (hz)) + " Hz";
    }

    juce::String MrToneEqView::formatSignedDb (double db)
    {
        if (db < -99.0)
            return utf8Minus() + utf8Infinity() + " dB";
        juce::String prefix;
        if (db < -0.049)
            prefix = utf8Minus();
        else if (db > 0.049)
            prefix = "+";
        return prefix + juce::String (std::abs (db), 1) + " dB";
    }

    juce::String MrToneEqView::formatPeakDb (float db)
    {
        if (! std::isfinite (db) || db < -99.0f)
            return utf8Minus() + utf8Infinity() + " dB";
        return formatSignedDb (static_cast<double> (db));
    }

    juce::String MrToneEqView::formatParamValue (int paramIndex, double value)
    {
        if (paramIndex == dsp::mrToneEq::lowFreqIndex || paramIndex == dsp::mrToneEq::highFreqIndex)
            return formatFrequency (value);
        return formatSignedDb (value);
    }

    std::optional<double> MrToneEqView::parseParamText (int paramIndex, const juce::String& text)
    {
        juce::String cleaned = text.trim();
        if (cleaned.isEmpty())
            return std::nullopt;
        cleaned = cleaned.replace (utf8Minus(), "-").replace (",", ".");
        const bool hasK = cleaned.containsIgnoreCase ("k");
        juce::String numeric;
        bool seenDot = false;
        bool seenSign = false;
        for (int idx = 0; idx < cleaned.length(); ++idx)
        {
            const juce::juce_wchar ch = cleaned[idx];
            if ((ch == '+' || ch == '-') && numeric.isEmpty() && ! seenSign)
            {
                numeric += ch;
                seenSign = true;
            }
            else if (ch >= '0' && ch <= '9')
            {
                numeric += ch;
            }
            else if (ch == '.' && ! seenDot)
            {
                numeric += ch;
                seenDot = true;
            }
            else if (! numeric.isEmpty())
            {
                break;
            }
        }
        if (numeric.isEmpty() || numeric == "-" || numeric == "+" || numeric == ".")
            return std::nullopt;
        double val = numeric.getDoubleValue();
        if (! std::isfinite (val))
            return std::nullopt;
        const bool isFreq = (paramIndex == dsp::mrToneEq::lowFreqIndex || paramIndex == dsp::mrToneEq::highFreqIndex);
        if (isFreq && hasK)
            val *= 1000.0;
        else if (paramIndex == dsp::mrToneEq::highFreqIndex && val > 0.0 && val <= 20.0)
            val *= 1000.0;
        return snapParamStep (paramIndex, val);
    }

    MrToneEqView::SpectrumFrame MrToneEqView::analyzeStereoBuffers (const float* preL, const float* preR,
                                                                    const float* postL, const float* postR,
                                                                    int numSamples, double sampleRate,
                                                                    bool computePre, bool computePost)
    {
        SpectrumFrame frame;
        frame.preDb.fill (-140.0f);
        frame.postDb.fill (-140.0f);
        frame.sampleRate = sampleRate > 1000.0 ? sampleRate : 48000.0;
        if (numSamples <= 0)
            return frame;

        constexpr int N = dsp::mrToneEq::analysisFftSize;
        const int count = std::min (N, numSamples);
        const int srcOffset = numSamples - count;
        const int dstOffset = N - count;

        float peakL = 0.0f;
        float peakR = 0.0f;
        if (postL != nullptr && postR != nullptr)
        {
            for (int i = 0; i < count; ++i)
            {
                peakL = std::max (peakL, std::fabs (postL[srcOffset + i]));
                peakR = std::max (peakR, std::fabs (postR[srcOffset + i]));
            }
        }
        frame.peakDbL = linearToDbfs (peakL);
        frame.peakDbR = linearToDbfs (peakR);

        static const std::array<float, N> hann = []
        {
            std::array<float, N> w {};
            for (int i = 0; i < N; ++i)
                w[static_cast<size_t> (i)] = static_cast<float> (0.5 - 0.5 * std::cos (kTau * static_cast<double> (i) / static_cast<double> (N)));
            return w;
        }();

        auto computePowerSpectrum = [&] (const float* chL, const float* chR, std::array<float, spectrumPoints>& destDb)
        {
            if (chL == nullptr || chR == nullptr)
                return;
            std::vector<float> bufL (static_cast<size_t> (2 * N), 0.0f);
            std::vector<float> bufR (static_cast<size_t> (2 * N), 0.0f);
            for (int i = 0; i < count; ++i)
            {
                const int at = dstOffset + i;
                const float w = hann[static_cast<size_t> (at)];
                bufL[static_cast<size_t> (2 * at)] = chL[srcOffset + i] * w;
                bufR[static_cast<size_t> (2 * at)] = chR[srcOffset + i] * w;
            }
            dsp::spectrum::fft (bufL, N);
            dsp::spectrum::fft (bufR, N);

            constexpr int halfN = N / 2;
            const double scale = 4.0 / static_cast<double> (N);
            std::array<double, halfN + 1> bins {};
            for (int k = 0; k <= halfN; ++k)
            {
                const auto idx = static_cast<size_t> (2 * k);
                const double reL = bufL[idx];
                const double imL = bufL[idx + 1];
                const double reR = bufR[idx];
                const double imR = bufR[idx + 1];
                // Averaged channel power preserves stereo energy even for opposite-polarity channels
                const double avgPower = 0.5 * (reL * reL + imL * imL + reR * reR + imR * imR);
                bins[static_cast<size_t> (k)] = std::sqrt (avgPower) * scale;
            }

            const double binFactor = static_cast<double> (N) / frame.sampleRate;
            constexpr int steps = spectrumPoints - 1;
            for (int i = 0; i <= steps; ++i)
            {
                const double f = 20.0 * std::pow (1000.0, static_cast<double> (i) / static_cast<double> (steps));
                const double pos = f * binFactor;
                if (pos >= static_cast<double> (halfN))
                {
                    destDb[static_cast<size_t> (i)] = -140.0f;
                    continue;
                }
                const int j = std::clamp (static_cast<int> (std::floor (pos)), 0, halfN - 1);
                const double frac = pos - static_cast<double> (j);
                double mag = bins[static_cast<size_t> (j)] + (bins[static_cast<size_t> (j + 1)] - bins[static_cast<size_t> (j)]) * frac;
                const int kLo = std::max (1, static_cast<int> (std::ceil (pos * 0.99)));
                const int kHi = std::min (halfN, static_cast<int> (std::floor (pos * 1.01)));
                for (int k = kLo; k <= kHi; ++k)
                    mag = std::max (mag, bins[static_cast<size_t> (k)]);
                destDb[static_cast<size_t> (i)] = static_cast<float> (20.0 * std::log10 (std::max (mag, 1.0e-7)));
            }
        };

        if (computePre)
            computePowerSpectrum (preL, preR, frame.preDb);
        if (computePost)
            computePowerSpectrum (postL, postR, frame.postDb);

        frame.valid = true;
        return frame;
    }

    // =========================================================================
    // Child widget definitions
    // =========================================================================
    struct MrToneEqView::HeaderButton final : public juce::Button
    {
        enum class Kind { identity, prevPreset, nextPreset, restore, copyBank };

        HeaderButton (MrToneEqView& o, Kind k, const juce::String& name)
            : juce::Button (name), owner (o), kind (k)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            if (kind == Kind::identity)
            {
                if (highlighted || down)
                {
                    g.setColour (colour::controlHover.withAlpha (0.28f));
                    g.fillRoundedRectangle (r.reduced (1.0f), 8.0f * s);
                }
                if (hasKeyboardFocus (false))
                    drawFocusRing (g, r, 8.0f * s);
                return;
            }

            if (kind == Kind::prevPreset || kind == Kind::nextPreset)
            {
                if (highlighted || down)
                {
                    g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.55f));
                    g.fillRoundedRectangle (r.reduced (1.5f), 6.0f * s);
                }
                const float ic = std::clamp (17.5f * s, 9.0f, 34.0f);
                tabler::draw (g, kind == Kind::prevPreset ? tabler::Icon::chevronLeft : tabler::Icon::chevronRight,
                              r.withSizeKeepingCentre (ic, ic),
                              isEnabled() ? colour::text : colour::textFaint, 1.8f);
                if (hasKeyboardFocus (false))
                    drawFocusRing (g, r.reduced (0.5f), 6.0f * s);
                return;
            }

            const float rad = 7.8f * s;
            const auto bg = down ? colour::controlDown : highlighted ? colour::controlHover : colour::control;
            g.setColour (bg);
            g.fillRoundedRectangle (r.reduced (0.5f), rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.cardStrokeColour());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            if (kind == Kind::restore)
            {
                const float ic = std::clamp (18.5f * s, 10.0f, 36.0f);
                tabler::draw (g, tabler::Icon::restore, r.withSizeKeepingCentre (ic, ic), colour::text, 1.8f);
            }
            else if (kind == Kind::copyBank)
            {
                const bool aToB = (owner.activeBank == 0);
                const float third = r.getWidth() / 3.0f;
                const float fSz = std::clamp (14.2f * s, 8.5f, 26.0f);
                g.setColour (colour::text);
                g.setFont (font (fSz, Weight::semibold));
                g.drawText (aToB ? "A" : "B", r.withWidth (third), juce::Justification::centred, false);
                g.drawText (aToB ? "B" : "A", r.withLeft (r.getRight() - third), juce::Justification::centred, false);
                const float ic = std::clamp (15.0f * s, 9.0f, 30.0f);
                tabler::draw (g, tabler::Icon::copyArrowRight, r.withSizeKeepingCentre (ic, ic), colour::text, 1.8f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrToneEqView& owner;
        Kind kind;
    };

    struct MrToneEqView::PresetSelectorButton final : public juce::Button
    {
        explicit PresetSelectorButton (MrToneEqView& o) : juce::Button ("Choose preset"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Choose preset");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            if (highlighted || down)
            {
                g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.45f));
                g.fillRect (r.reduced (1.0f, 2.0f));
            }
            auto inner = r.reduced (std::max (5.0f, 8.0f * s), 1.0f);
            const float ic = std::clamp (15.5f * s, 9.0f, 28.0f);
            tabler::draw (g, tabler::Icon::search, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.75f);
            inner.removeFromLeft (std::max (4.0f, 7.0f * s));
            const auto chevBox = inner.removeFromRight (std::max (11.0f, 16.0f * s));
            drawChevronDown (g, chevBox, colour::textDim, 1.6f);

            const juce::String lbl = owner.currentPresetLabel();
            const float fSz = (s < 0.70f) ? std::clamp (16.0f * s, 9.5f, 22.0f)
                            : (lbl.length() > 21 ? std::clamp (12.4f * s, 9.0f, 24.0f) : std::clamp (13.4f * s, 9.5f, 26.0f));
            g.setColour (colour::text);
            g.setFont (font (fSz, Weight::semibold));
            g.drawText (lbl, inner, juce::Justification::centredLeft, true);

            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (0.5f), 4.0f * s);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrToneEqView& owner;
    };

    struct MrToneEqView::BankToggleButton final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BankToggleButton (MrToneEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("A/B comparison bank selector");
            setTooltip ("Switch between comparison Bank A and Bank B (independent parameter snapshots)");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = 7.8f * s;
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.cardStrokeColour());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float pad = std::max (2.0f, 3.2f * s);
            const float halfW = (r.getWidth() - 2.0f * pad) * 0.5f;
            const float innerH = r.getHeight() - 2.0f * pad;
            const float pillX = r.getX() + pad + static_cast<float> (owner.activeBank) * halfW;
            g.setColour (colour::accent);
            g.fillRoundedRectangle (pillX, r.getY() + pad, halfW, innerH, 5.4f * s);

            const float fSz = std::clamp ((s < 0.70f ? 16.5f : 14.0f) * s, 9.0f, 26.0f);
            g.setFont (font (fSz, Weight::semibold));
            for (int b = 0; b < 2; ++b)
            {
                const auto cell = juce::Rectangle<float> (r.getX() + pad + static_cast<float> (b) * halfW, r.getY() + pad, halfW, innerH);
                g.setColour (b == owner.activeBank ? colour::onAccent : colour::textDim);
                g.drawText (b == 0 ? "A" : "B", cell, juce::Justification::centred, false);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int target = e.position.x < static_cast<float> (getWidth()) * 0.5f ? 0 : 1;
            owner.selectBank (target);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)
            {
                owner.selectBank (0);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.selectBank (1);
                return true;
            }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.selectBank (1 - owner.activeBank);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrToneEqView& owner;
    };

    struct MrToneEqView::ActiveSwitchButton final : public juce::Button
    {
        explicit ActiveSwitchButton (MrToneEqView& o) : juce::Button ("Active"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Plug-in processing Active / Bypass");
            setTooltip ("Toggle host processing Active or Bypassed (preserves parameters; Undo supported)");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool /*down*/) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const bool active = ! owner.bypassed;

            const float pillW = std::clamp (49.0f * s, 26.0f, 96.0f);
            const float pillH = std::clamp (23.4f * s, 13.0f, 46.0f);
            const auto pill = juce::Rectangle<float> (r.getRight() - pillW - 1.0f, r.getCentreY() - pillH * 0.5f, pillW, pillH);
            const auto textBox = juce::Rectangle<float> (r.getX(), r.getY(), std::max (20.0f, pill.getX() - r.getX() - 10.0f * s), r.getHeight());

            const juce::String label = active ? "Active" : (s < 0.70f ? "Bypass" : "Bypassed");
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((s < 0.70f ? 15.8f : 13.8f) * s, 9.0f, 26.0f), Weight::semibold));
            g.drawText (label, textBox, juce::Justification::centredRight, false);

            const float rx = pillH * 0.5f;
            g.setColour (active ? colour::accent : (highlighted ? colour::controlHover : colour::control));
            g.fillRoundedRectangle (pill, rx);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::lineStrong);
            g.drawRoundedRectangle (pill.reduced (0.5f), rx, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float thumbR = std::clamp (8.0f * s, 4.2f, 16.0f);
            const float thumbCx = active ? (pill.getRight() - rx) : (pill.getX() + rx);
            g.setColour (active ? colour::onAccent : colour::textDim);
            g.fillEllipse (thumbCx - thumbR, pill.getCentreY() - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrToneEqView& owner;
    };

    struct MrToneEqView::ToolbarToggleButton final : public juce::Button
    {
        enum class Role { compare, pre, post, hold, range };

        ToolbarToggleButton (MrToneEqView& o, Role r, const juce::String& name)
            : juce::Button (name), owner (o), role (r)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = 6.0f * s;

            bool on = false;
            juce::Colour onCol = colour::accent;
            juce::String btnLabel;
            switch (role)
            {
                case Role::compare:
                    on = owner.compareOtherBank;
                    onCol = owner.compareBlueColour();
                    btnLabel = owner.activeBank == 0 ? "Compare B" : "Compare A";
                    break;
                case Role::pre:
                    on = owner.showPre;
                    onCol = owner.compareBlueColour();
                    btnLabel = "Pre";
                    break;
                case Role::post:
                    on = owner.showPost;
                    onCol = owner.lowShelfColour();
                    btnLabel = "Post";
                    break;
                case Role::hold:
                    on = owner.holdActive;
                    onCol = owner.sumGoldColour();
                    btnLabel = on ? "Held" : "Hold";
                    break;
                case Role::range:
                    on = false;
                    onCol = colour::accent;
                    btnLabel = utf8PlusMinus() + juce::String (owner.plotRangeDb) + " dB";
                    break;
            }

            const auto bg = on ? onCol : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            const auto border = hasKeyboardFocus (false) ? colour::accent : (on ? onCol : owner.cardHairlineColour());
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto fg = on ? textOnColour (onCol) : colour::text;
            const float fSz = std::clamp ((role == Role::range ? 11.7f : 12.0f) * s, 8.5f, 24.0f);
            g.setColour (fg);
            g.setFont (font (fSz, Weight::semibold));
            g.drawText (btnLabel, r.reduced (2.0f, 0.0f), juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrToneEqView& owner;
        Role role;
    };

    struct MrToneEqView::ShelfNodeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        ShelfNodeHandle (MrToneEqView& o, int shelfIdx) : owner (o), shelf (shelfIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
            refreshAccessibility();
        }

        void refreshAccessibility()
        {
            const int freqIdx = shelf == 0 ? dsp::mrToneEq::lowFreqIndex : dsp::mrToneEq::highFreqIndex;
            const int gainIdx = shelf == 0 ? dsp::mrToneEq::lowGainIndex : dsp::mrToneEq::highGainIndex;
            const juce::String shelfName = shelf == 0 ? "Low shelf handle" : "High shelf handle";
            setTitle (shelfName);
            setTooltip (shelfName + " " + utf8Middot() + " "
                        + MrToneEqView::formatParamValue (freqIdx, owner.cachedParams[static_cast<size_t> (freqIdx)])
                        + " " + utf8Middot() + " "
                        + MrToneEqView::formatParamValue (gainIdx, owner.cachedParams[static_cast<size_t> (gainIdx)])
                        + " (drag 2-axis, Shift fine, arrows nudge, Enter exact, double-click resets)");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float cx = r.getCentreX();
            const float cy = r.getCentreY();
            const juce::Colour col = owner.bypassed ? colour::textDim
                                   : (shelf == 0 ? owner.lowShelfColour() : owner.highShelfColour());

            const float haloR = 13.0f * s;
            const float ringR = 8.0f * s;
            const float dotR = 3.4f * s;

            g.setColour (col.withAlpha (hovering || dragging ? 0.28f : 0.16f));
            g.fillEllipse (cx - haloR, cy - haloR, haloR * 2.0f, haloR * 2.0f);

            g.setColour (colour::canvas);
            g.fillEllipse (cx - ringR, cy - ringR, ringR * 2.0f, ringR * 2.0f);
            g.setColour (col);
            g.drawEllipse (cx - ringR, cy - ringR, ringR * 2.0f, ringR * 2.0f, std::max (1.5f, 2.3f * s));
            g.fillEllipse (cx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);

            if (hasKeyboardFocus (false))
            {
                const float focR = 14.0f * s;
                g.setColour (colour::accent);
                g.drawEllipse (cx - focR, cy - focR, focR * 2.0f, focR * 2.0f, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override
        {
            hovering = true;
            owner.hoverVisible = false;
            repaint();
            owner.repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hovering = false;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.openOverlay (OverlayKind::numericEntry, shelf == 0 ? -2 : -3);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            const auto vt = owner.computeTransform();
            const auto posInOwner = e.getEventRelativeTo (&owner).position;
            const juce::Point<float> ptrLogical (vt.lx (posInOwner.x), vt.ly (posInOwner.y));
            const auto nodeLogical = MrToneEqView::shelfHandleLogicalPos (shelf, owner.cachedParams, owner.plotRangeDb);
            owner.dragGrabOffsetLogical = nodeLogical - ptrLogical;
            dragOriginLogical = ptrLogical;
            owner.beginNodeDrag (shelf);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto vt = owner.computeTransform();
            const auto posInOwner = e.getEventRelativeTo (&owner).position;
            const juce::Point<float> ptrLogical (vt.lx (posInOwner.x), vt.ly (posInOwner.y));
            const float fine = e.mods.isShiftDown() ? 0.18f : 1.0f;
            const auto delta = (ptrLogical - dragOriginLogical) * fine;
            const auto targetLogical = dragOriginLogical + delta + owner.dragGrabOffsetLogical;
            owner.updateNodeDragLogical (shelf, targetLogical.x, targetLogical.y);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endNodeDrag (false);
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endNodeDrag (true);
            }
            owner.resetShelfPair (shelf);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && dragging)
            {
                dragging = false;
                owner.endNodeDrag (true);
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            const int freqIdx = shelf == 0 ? dsp::mrToneEq::lowFreqIndex : dsp::mrToneEq::highFreqIndex;
            const int gainIdx = shelf == 0 ? dsp::mrToneEq::lowGainIndex : dsp::mrToneEq::highGainIndex;
            if (k.getKeyCode() == juce::KeyPress::leftKey)  { owner.stepParamByKey (freqIdx, -1, fine); return true; }
            if (k.getKeyCode() == juce::KeyPress::rightKey) { owner.stepParamByKey (freqIdx,  1, fine); return true; }
            if (k.getKeyCode() == juce::KeyPress::upKey)    { owner.stepParamByKey (gainIdx,  1, fine); return true; }
            if (k.getKeyCode() == juce::KeyPress::downKey)  { owner.stepParamByKey (gainIdx, -1, fine); return true; }
            if (k == juce::KeyPress::returnKey)
            {
                owner.openOverlay (OverlayKind::numericEntry, shelf == 0 ? -2 : -3);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.resetShelfPair (shelf);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endNodeDrag (false);
            }
            repaint();
        }

        MrToneEqView& owner;
        int shelf = 0;
        bool hovering = false;
        bool dragging = false;
        juce::Point<float> dragOriginLogical {};
    };

    struct MrToneEqView::DialControl final : public juce::Component, public juce::SettableTooltipClient
    {
        DialControl (MrToneEqView& o, int paramIdx) : owner (o), paramIndex (paramIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            refreshAccessibility();
        }

        void refreshAccessibility()
        {
            const auto i = static_cast<size_t> (paramIndex);
            setTitle (kParamUiLabels[i]);
            setTooltip (juce::String (kParamUiLabels[i]) + " " + utf8Middot() + " "
                        + MrToneEqView::formatParamValue (paramIndex, owner.cachedParams[i])
                        + " (drag vertically, Shift fine, scroll, arrows, Enter exact, double-click resets)");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float cx = r.getCentreX();
            const float cy = r.getCentreY();
            const bool isBig = (paramIndex == dsp::mrToneEq::lowGainIndex || paramIndex == dsp::mrToneEq::highGainIndex);
            const float radius = (isBig ? 32.0f : 28.0f) * s;
            const auto i = static_cast<size_t> (paramIndex);
            const float value = owner.cachedParams[i];
            const bool bipolar = (kParamMins[i] < 0.0f);
            const juce::Colour toneCol = owner.bypassed ? colour::textDim : owner.paramToneColour (paramIndex);

            const double norm = paramToNorm (paramIndex, static_cast<double> (value));
            const float angleDeg = static_cast<float> (-139.0 + 278.0 * norm);
            const float zeroDeg = bipolar ? 0.0f : -139.0f;

            // 32 radial ticks
            const juce::Colour minorTick = colour::raised.interpolatedWith (colour::text, 0.34f);
            for (int k = 0; k <= 32; ++k)
            {
                const float deg = -139.0f + 278.0f * static_cast<float> (k) / 32.0f;
                const bool major = (k % 4 == 0);
                const auto p0 = polarPoint (cx, cy, radius + 3.5f * s, deg);
                const auto p1 = polarPoint (cx, cy, radius + (major ? 6.8f : 4.8f) * s, deg);
                g.setColour (major ? colour::textDim : minorTick);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.6f, (major ? 1.2f : 0.8f) * s));
            }

            // Track arc (-139..+139 deg from 12 o'clock)
            const float startRad = static_cast<float> (-139.0 * kPi / 180.0);
            const float endRad = static_cast<float> (139.0 * kPi / 180.0);
            {
                juce::Path track;
                track.addCentredArc (cx, cy, radius, radius, 0.0f, startRad, endRad, true);
                g.setColour (colour::raised.interpolatedWith (colour::text, 0.24f));
                g.strokePath (track, juce::PathStrokeType (std::max (1.8f, 3.0f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Active value arc
            if (std::abs (angleDeg - zeroDeg) > 0.2f)
            {
                const float a0 = static_cast<float> (std::min (zeroDeg, angleDeg) * kPi / 180.0);
                const float a1 = static_cast<float> (std::max (zeroDeg, angleDeg) * kPi / 180.0);
                juce::Path activeArc;
                activeArc.addCentredArc (cx, cy, radius, radius, 0.0f, a0, a1, true);
                g.setColour (toneCol);
                g.strokePath (activeArc, juce::PathStrokeType (std::max (2.0f, 3.3f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 12 o'clock accent reference mark on bipolar dials
            if (bipolar)
            {
                const auto p0 = polarPoint (cx, cy, radius + 3.4f * s, 0.0f);
                const auto p1 = polarPoint (cx, cy, radius + 7.0f * s, 0.0f);
                g.setColour (toneCol);
                g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (1.2f, 1.75f * s));
            }

            // Soft drop shadow under cap
            {
                const float shR = radius * 0.98f;
                juce::ColourGradient sh (colour::canvas.withAlpha (0.85f), cx, cy + 2.5f * s,
                                         colour::canvas.withAlpha (0.0f), cx, cy + 2.5f * s + shR, true);
                g.setGradientFill (sh);
                g.fillEllipse (cx - shR, cy + 2.5f * s - shR, shR * 2.0f, shR * 2.0f);
            }

            // Outer housing ring & alloy bevel
            const float outerR = radius * 0.90f;
            g.setColour (colour::canvas);
            g.fillEllipse (cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f);

            const float alloyR = radius * 0.86f;
            {
                juce::ColourGradient alloy (colour::controlHover.interpolatedWith (colour::text, 0.50f), cx, cy - alloyR,
                                            colour::controlHover.interpolatedWith (colour::text, 0.25f), cx, cy + alloyR, false);
                alloy.addColour (0.35, colour::controlHover.interpolatedWith (colour::text, 0.16f));
                alloy.addColour (0.68, colour::canvas);
                g.setGradientFill (alloy);
                g.fillEllipse (cx - alloyR, cy - alloyR, alloyR * 2.0f, alloyR * 2.0f);
            }

            const float rimR = radius * 0.80f;
            g.setColour (colour::controlHover);
            g.fillEllipse (cx - rimR, cy - rimR, rimR * 2.0f, rimR * 2.0f);

            // Machined dial face with radial highlight & concentric subtle grooves
            const float faceR = radius * 0.75f;
            {
                juce::ColourGradient faceGrad (colour::controlHover.interpolatedWith (colour::text, 0.14f),
                                               cx - faceR * 0.15f, cy - faceR * 0.35f,
                                               colour::controlHover.interpolatedWith (colour::canvas, 0.45f),
                                               cx + faceR * 0.7f, cy + faceR * 0.8f, true);
                g.setGradientFill (faceGrad);
                g.fillEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f);
                g.setColour (colour::canvas);
                g.drawEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f, std::max (0.6f, 0.7f * s));
            }
            const float innerRimR = radius * 0.70f;
            g.setColour (colour::controlHover.interpolatedWith (colour::text, 0.14f));
            g.drawEllipse (cx - innerRimR, cy - innerRimR, innerRimR * 2.0f, innerRimR * 2.0f, std::max (0.5f, 0.7f * s));

            const juce::Colour grooveCol = colour::controlHover.interpolatedWith (colour::text, 0.13f);
            g.setColour (grooveCol);
            for (int j = 0; j < 4; ++j)
            {
                const float gr = radius * (0.25f + 0.088f * static_cast<float> (j));
                g.drawEllipse (cx - gr, cy - gr, gr * 2.0f, gr * 2.0f, std::max (0.3f, 0.35f * s));
            }

            // Crisp pointer needle (dark under-stroke + bright foreground stroke)
            const auto n0 = polarPoint (cx, cy, radius * 0.23f, angleDeg);
            const auto n1 = polarPoint (cx, cy, radius * 0.66f, angleDeg);
            g.setColour (colour::canvas);
            g.drawLine (n0.x, n0.y, n1.x, n1.y, std::max (2.0f, 3.3f * s));
            g.setColour (colour::text);
            g.drawLine (n0.x, n0.y, n1.x, n1.y, std::max (1.4f, 2.3f * s));

            // Glowing tip indicator dot on the value arc
            const auto tip = polarPoint (cx, cy, radius, angleDeg);
            const float tipR = std::max (1.6f, 2.55f * s);
            g.setColour (toneCol);
            g.fillEllipse (tip.x - tipR, tip.y - tipR, tipR * 2.0f, tipR * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (tip.x - tipR, tip.y - tipR, tipR * 2.0f, tipR * 2.0f, std::max (0.6f, 0.95f * s));

            if (hasKeyboardFocus (false))
            {
                const float focR = radius + 8.5f * s;
                g.setColour (colour::accent);
                g.drawEllipse (cx - focR, cy - focR, focR * 2.0f, focR * 2.0f, 1.8f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.openOverlay (OverlayKind::numericEntry, paramIndex);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            gestureStarted = false;
            dragStartY = e.position.y;
            dragStartNorm = paramToNorm (paramIndex, static_cast<double> (owner.cachedParams[static_cast<size_t> (paramIndex)]));
            dragGestureChannel = owner.channel();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float dy = dragStartY - e.position.y;
            if (! gestureStarted && std::abs (dy) < 1.5f)
                return;
            if (! gestureStarted)
            {
                owner.studio.checkpoint();
                owner.studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                                owner.effectId, kParamIds[static_cast<size_t> (paramIndex)], true);
                gestureStarted = true;
            }
            const float s = std::max (0.5f, owner.currentScale());
            const double fine = e.mods.isShiftDown() ? 0.18 : 1.0;
            const double nextNorm = std::clamp (dragStartNorm + (static_cast<double> (dy) / (160.0 * static_cast<double> (s))) * fine, 0.0, 1.0);
            const float nextVal = static_cast<float> (MrToneEqView::snapParamStep (paramIndex, normToParam (paramIndex, nextNorm)));
            owner.writeParam (paramIndex, nextVal, false);
        }

        void mouseUp (const juce::MouseEvent&) override { closeGesture(); }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            closeGesture();
            owner.writeParam (paramIndex, kParamDefaults[static_cast<size_t> (paramIndex)], true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            const int dir = wheel.deltaY > 0.0f ? 1 : -1;
            owner.stepParamByKey (paramIndex, dir, e.mods.isShiftDown());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const bool fine = k.getModifiers().isShiftDown();
            if (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (paramIndex, 1, fine);
                return true;
            }
            if (k.getKeyCode() == juce::KeyPress::downKey || k.getKeyCode() == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (paramIndex, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                owner.openOverlay (OverlayKind::numericEntry, paramIndex);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.writeParam (paramIndex, kParamDefaults[static_cast<size_t> (paramIndex)], true);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { closeGesture(); repaint(); }

        void closeGesture()
        {
            if (gestureStarted)
            {
                owner.studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                                owner.effectId, kParamIds[static_cast<size_t> (paramIndex)], false);
                gestureStarted = false;
            }
            dragging = false;
        }

        MrToneEqView& owner;
        int paramIndex = 0;
        bool dragging = false;
        bool gestureStarted = false;
        int dragGestureChannel = -1;
        float dragStartY = 0.0f;
        double dragStartNorm = 0.5;
    };

    struct MrToneEqView::ReadoutPillButton final : public juce::Button
    {
        ReadoutPillButton (MrToneEqView& o, int paramIdx)
            : juce::Button (juce::String ("Edit ") + kParamUiLabels[static_cast<size_t> (paramIdx)]),
              owner (o), paramIndex (paramIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (getName());
            setTooltip ("Click or press Enter to enter exact " + juce::String (kParamUiLabels[static_cast<size_t> (paramIdx)]) + " value");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = 4.0f * s;
            g.setColour (down ? colour::controlDown : colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (highlighted ? owner.cardStrokeColour() : owner.cardHairlineColour()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto i = static_cast<size_t> (paramIndex);
            const juce::Colour toneCol = owner.bypassed ? colour::textDim : owner.paramToneColour (paramIndex);
            g.setColour (toneCol);
            g.setFont (monoFont (std::clamp (12.6f * s, 8.5f, 24.0f)));
            g.drawText (MrToneEqView::formatParamValue (paramIndex, owner.cachedParams[i]),
                        r.reduced (3.0f, 0.0f), juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrToneEqView& owner;
        int paramIndex = 0;
    };

    struct MrToneEqView::FooterActionButton final : public juce::Button
    {
        enum class Kind { controls, init, save, del, help, look, undo, redo, zoom };

        FooterActionButton (MrToneEqView& o, Kind k, const juce::String& name)
            : juce::Button (name), owner (o), kind (k)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = 6.0f * s;

            if (kind == Kind::controls)
            {
                const bool open = (owner.activeOverlay == OverlayKind::controlsDrawer);
                g.setColour (open ? colour::accent : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control));
                g.fillRoundedRectangle (r.reduced (0.5f), rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : (open ? colour::accent : owner.cardStrokeColour()));
                g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

                const auto fg = open ? colour::onAccent : colour::text;
                const auto icCol = open ? colour::onAccent : colour::textDim;
                auto inner = r.reduced (std::max (3.0f, 8.0f * s), 1.0f);
                const float ic = std::clamp (14.5f * s, 7.5f, 26.0f);
                drawListDetailsIcon (g, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), icCol, std::max (1.1f, 1.5f * s));
                inner.removeFromLeft (std::max (2.5f, 6.0f * s));
                g.setColour (fg);
                g.setFont (font (std::clamp (12.0f * s, 6.8f, 23.0f), Weight::semibold));
                g.drawFittedText ("Controls " + utf8Middot() + " 6", inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
                return;
            }

            if (highlighted || down)
            {
                g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (isEnabled() ? 0.55f : 0.0f));
                g.fillRoundedRectangle (r.reduced (1.0f), rad);
            }
            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (0.5f), rad);

            const float fSz = std::clamp (12.0f * s, 6.8f, 23.0f);
            if (kind == Kind::init)
            {
                g.setColour (colour::text);
                g.setFont (font (fSz, Weight::semibold));
                g.drawFittedText ("Init", r.toNearestInt(), juce::Justification::centred, 1, 0.75f);
            }
            else if (kind == Kind::save)
            {
                auto inner = r.reduced (std::max (2.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (14.5f * s, 7.5f, 26.0f);
                drawFloppySaveIcon (g, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, std::max (1.0f, 1.45f * s));
                inner.removeFromLeft (std::max (2.0f, 5.0f * s));
                g.setColour (colour::text);
                g.setFont (font (fSz, Weight::semibold));
                g.drawFittedText ("Save", inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
            }
            else if (kind == Kind::del)
            {
                const auto col = isEnabled() ? colour::text : colour::raised.interpolatedWith (colour::text, 0.54f);
                g.setColour (col);
                g.setFont (font (fSz, Weight::medium));
                g.drawFittedText ("Delete", r.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }
            else if (kind == Kind::help)
            {
                auto inner = r.reduced (std::max (2.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (15.0f * s, 7.5f, 26.0f);
                drawInfoCircleIcon (g, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, std::max (1.0f, 1.55f * s));
                inner.removeFromLeft (std::max (2.0f, 5.0f * s));
                g.setColour (colour::textDim);
                g.setFont (font (fSz, Weight::semibold));
                g.drawFittedText ("Help", inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
            }
            else if (kind == Kind::look)
            {
                auto inner = r.reduced (std::max (2.0f, 6.0f * s), 0.0f);
                const float ic = std::clamp (17.0f * s, 8.5f, 30.0f);
                tabler::draw (g, tabler::Icon::palette, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.7f);
                inner.removeFromLeft (std::max (3.0f, 6.0f * s));
                g.setColour (colour::textDim);
                g.setFont (font (fSz, Weight::medium));
                g.drawText (currentLook().name, inner, juce::Justification::centredLeft, true);
            }
            else if (kind == Kind::undo || kind == Kind::redo)
            {
                const auto col = isEnabled() ? colour::textDim : colour::raised.interpolatedWith (colour::text, 0.30f);
                const float ic = std::clamp (19.0f * s, 9.5f, 34.0f);
                drawCurvedUndoRedoIcon (g, r.withSizeKeepingCentre (ic, ic), kind == Kind::redo, col, std::max (1.2f, 1.7f * s));
            }
            else if (kind == Kind::zoom)
            {
                auto inner = r.reduced (std::max (2.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (17.0f * s, 8.5f, 30.0f);
                tabler::draw (g, tabler::Icon::zoomIn, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.7f);
                const auto chevBox = inner.removeFromRight (std::max (8.0f, 16.0f * s));
                drawChevronDown (g, chevBox, colour::textDim, std::max (1.1f, 1.6f * s));
                g.setColour (colour::text);
                g.setFont (font (std::clamp (12.5f * s, 7.0f, 24.0f), Weight::semibold));
                g.drawFittedText (juce::String (juce::roundToInt (owner.currentScale() * 100.0f)) + "%",
                                  inner.toNearestInt(), juce::Justification::centred, 1, 0.72f);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrToneEqView& owner;
        Kind kind;
    };

    struct MrToneEqView::ResizeGripControl final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeGripControl (MrToneEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize editor (50% to 200%)");
            setTooltip ("Drag to resize (50% - 200%). Double-click or press Enter for 100%. Right-click for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float ic = std::clamp (18.0f * s, 10.0f, 34.0f);
            tabler::draw (g, tabler::Icon::resizeCorner, r.withSizeKeepingCentre (ic, ic),
                          hovering || dragging || hasKeyboardFocus (false) ? colour::accent : colour::textDim, 1.8f);
            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (1.0f), 4.0f * s);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showZoomMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            startScale = owner.currentScale();
            startScreen = e.getScreenPosition();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto delta = e.getScreenPosition() - startScreen;
            const float dx = static_cast<float> (delta.x) / static_cast<float> (baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (baseHeight);
            const float next = clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
        }

        void mouseUp (const juce::MouseEvent&) override { dragging = false; repaint(); }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (owner.onScaleRequested)
                    owner.onScaleRequested (defaultScale);
                return true;
            }
            return false;
        }

        MrToneEqView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================
    // Owner-contained non-modal overlay (strictly inside host bounds)
    // =========================================================================
    struct MrToneEqView::OwnerOverlay final : public juce::Component
    {
        struct ScrollContent final : public juce::Component
        {
            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::raised);
                if (customPaint)
                    customPaint (g, getLocalBounds());
            }
            std::function<void (juce::Graphics&, juce::Rectangle<int>)> customPaint;
        };

        struct ParamSliderRow final : public juce::Component
        {
            ParamSliderRow (MrToneEqView& o, int idx) : owner (o), paramIdx (idx)
            {
                const auto i = static_cast<size_t> (idx);
                slider.setSliderStyle (juce::Slider::LinearHorizontal);
                slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                slider.setRange (kParamMins[i], kParamMaxs[i], 0.0);
                slider.setDoubleClickReturnValue (true, kParamDefaults[i]);
                if (kParamLog[i])
                    slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (kParamMins[i]) * kParamMaxs[i]));
                slider.setTitle (kParamUiLabels[i]);
                slider.onDragStart = [this]
                {
                    owner.studio.checkpoint();
                    gestureCh = owner.channel();
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, gestureCh,
                                                    owner.effectId, kParamIds[static_cast<size_t> (paramIdx)], true);
                };
                slider.onDragEnd = [this]
                {
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, gestureCh,
                                                    owner.effectId, kParamIds[static_cast<size_t> (paramIdx)], false);
                };
                slider.onValueChange = [this]
                {
                    const float v = static_cast<float> (MrToneEqView::snapParamStep (paramIdx, slider.getValue()));
                    owner.writeParam (paramIdx, v, false);
                    repaint();
                };
                addAndMakeVisible (slider);
                syncValue();
            }

            void syncValue()
            {
                if (! slider.isMouseButtonDown())
                    slider.setValue (owner.cachedParams[static_cast<size_t> (paramIdx)], juce::dontSendNotification);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds();
                g.setColour (colour::hairline);
                g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);
                auto left = r.removeFromLeft (115);
                g.setColour (colour::text);
                g.setFont (font (12.5f, Weight::medium));
                g.drawText (kParamUiLabels[static_cast<size_t> (paramIdx)], left.reduced (4, 0), juce::Justification::centredLeft, true);
                auto right = r.removeFromRight (84);
                g.setColour (owner.paramToneColour (paramIdx));
                g.setFont (monoFont (12.0f));
                g.drawText (MrToneEqView::formatParamValue (paramIdx, owner.cachedParams[static_cast<size_t> (paramIdx)]),
                            right.reduced (4, 0), juce::Justification::centredRight, true);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromLeft (118);
                r.removeFromRight (88);
                slider.setBounds (r.reduced (4, 4));
            }

            MrToneEqView& owner;
            int paramIdx = 0;
            int gestureCh = -1;
            juce::Slider slider;
        };

        explicit OwnerOverlay (MrToneEqView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setOpaque (false);
            closeBtn.setButtonText ("Close");
            closeBtn.setTitle ("Close overlay (Esc)");
            closeBtn.setTooltip ("Close (Esc)");
            closeBtn.onClick = [this] { owner.closeOverlay(); };
            addAndMakeVisible (closeBtn);

            viewport.setScrollBarsShown (true, false);
            viewport.setViewedComponent (&content, false);
            addAndMakeVisible (viewport);
        }

        ~OwnerOverlay() override
        {
            viewport.setViewedComponent (nullptr, false);
        }

        void rebuild (OverlayKind kind, int targetParam)
        {
            currentKind = kind;
            target = targetParam;
            content.removeAllChildren();
            content.customPaint = nullptr;
            sliderRows.clear();
            actionButtons.clear();
            choiceButtons.clear();
            editors.clear();
            editorParamIndices.clear();
            searchEditor.reset();
            errorLabel.clear();

            if (kind == OverlayKind::controlsDrawer)
            {
                titleText = "Mr Tone EQ " + utf8Middot() + " All Controls (6) " + utf8Middot() + " Bank " + (owner.activeBank == 0 ? "A" : "B");
                for (int idx : kVisualOrder)
                {
                    auto* row = sliderRows.add (new ParamSliderRow (owner, idx));
                    content.addAndMakeVisible (row);
                }
            }
            else if (kind == OverlayKind::presetPicker)
            {
                titleText = "Presets";
                searchEditor = std::make_unique<juce::TextEditor>();
                searchEditor->setTextToShowWhenEmpty ("Search presets...", colour::textDim);
                searchEditor->setTitle ("Search presets");
                searchEditor->onTextChange = [this] { populatePresetChoices(); };
                searchEditor->onEscapeKey = [this] { owner.closeOverlay(); };
                content.addAndMakeVisible (*searchEditor);
                populatePresetChoices();
            }
            else if (kind == OverlayKind::numericEntry)
            {
                std::vector<int> ids;
                if (targetParam == -2)
                {
                    titleText = "Low Shelf " + utf8Middot() + " Exact Entry";
                    ids = { dsp::mrToneEq::lowFreqIndex, dsp::mrToneEq::lowGainIndex };
                }
                else if (targetParam == -3)
                {
                    titleText = "High Shelf " + utf8Middot() + " Exact Entry";
                    ids = { dsp::mrToneEq::highFreqIndex, dsp::mrToneEq::highGainIndex };
                }
                else if (targetParam >= 0 && targetParam < numParams)
                {
                    titleText = juce::String (kParamUiLabels[static_cast<size_t> (targetParam)]) + " " + utf8Middot() + " Exact Entry";
                    ids = { targetParam };
                }
                else
                {
                    titleText = "All Controls " + utf8Middot() + " Exact Entry";
                    for (int id : kVisualOrder)
                        ids.push_back (id);
                }
                editorParamIndices = ids;
                for (int id : ids)
                {
                    auto* ed = editors.add (new juce::TextEditor());
                    ed->setTitle (kParamUiLabels[static_cast<size_t> (id)]);
                    ed->setText (MrToneEqView::formatParamValue (id, owner.cachedParams[static_cast<size_t> (id)]), false);
                    ed->setSelectAllWhenFocused (true);
                    ed->onReturnKey = [this] { commitNumericEntry(); };
                    ed->onEscapeKey = [this] { owner.closeOverlay(); };
                    content.addAndMakeVisible (ed);
                }
                auto* defBtn = actionButtons.add (new juce::TextButton ("Defaults"));
                defBtn->onClick = [this]
                {
                    for (int idx = 0; idx < editors.size(); ++idx)
                    {
                        const int pIdx = editorParamIndices[static_cast<size_t> (idx)];
                        editors[idx]->setText (MrToneEqView::formatParamValue (pIdx, kParamDefaults[static_cast<size_t> (pIdx)]), false);
                    }
                };
                content.addAndMakeVisible (defBtn);
                auto* applyBtn = actionButtons.add (new juce::TextButton ("Apply"));
                applyBtn->onClick = [this] { commitNumericEntry(); };
                content.addAndMakeVisible (applyBtn);
            }
            else if (kind == OverlayKind::savePreset)
            {
                titleText = "Save User Preset";
                auto* ed = editors.add (new juce::TextEditor());
                ed->setTitle ("Preset name");
                ed->setInputRestrictions (24);
                ed->setTextToShowWhenEmpty ("My tone setting", colour::textDim);
                ed->onReturnKey = [this] { commitSavePreset(); };
                ed->onEscapeKey = [this] { owner.closeOverlay(); };
                content.addAndMakeVisible (ed);
                auto* saveBtnPtr = actionButtons.add (new juce::TextButton ("Save preset"));
                saveBtnPtr->onClick = [this] { commitSavePreset(); };
                content.addAndMakeVisible (saveBtnPtr);
            }
            else if (kind == OverlayKind::deletePreset)
            {
                titleText = "Delete User Preset";
                auto* confirmBtn = actionButtons.add (new juce::TextButton ("Delete preset"));
                confirmBtn->onClick = [this]
                {
                    owner.deleteCurrentUserPresetDirect();
                    owner.closeOverlay();
                };
                content.addAndMakeVisible (confirmBtn);
                auto* cancelBtn = actionButtons.add (new juce::TextButton ("Cancel"));
                cancelBtn->onClick = [this] { owner.closeOverlay(); };
                content.addAndMakeVisible (cancelBtn);
            }
            else if (kind == OverlayKind::rangePicker)
            {
                titleText = "Response Range";
                for (int rng : { 6, 12, 18, 24 })
                {
                    const juce::String prefix = (owner.plotRangeDb == rng) ? "* " : "";
                    auto* b = choiceButtons.add (new juce::TextButton (prefix + utf8PlusMinus() + juce::String (rng) + " dB"));
                    b->onClick = [this, rng]
                    {
                        owner.setRangeDb (rng);
                        owner.closeOverlay();
                    };
                    content.addAndMakeVisible (b);
                }
            }
            else if (kind == OverlayKind::lookPicker)
            {
                titleText = "Look";
                const auto curId = currentLook().id;
                for (const auto& lk : ui::looks())
                {
                    const juce::String prefix = (lk.id == curId) ? "* " : "";
                    auto* b = choiceButtons.add (new juce::TextButton (prefix + lk.name));
                    const std::string idStr = lk.id.toStdString();
                    b->onClick = [this, idStr]
                    {
                        owner.applyLookSelection (idStr);
                        owner.closeOverlay();
                    };
                    content.addAndMakeVisible (b);
                }
            }
            else if (kind == OverlayKind::helpGuide)
            {
                titleText = "Mr Tone EQ " + utf8Middot() + " Guide & Controls";
                buildHelpPaint();
            }

            resized();
            repaint();
            if (searchEditor != nullptr)
                searchEditor->grabKeyboardFocus();
            else if (! editors.isEmpty())
                editors[0]->grabKeyboardFocus();
            else
                grabKeyboardFocus();
        }

        void syncSliders()
        {
            for (auto* row : sliderRows)
                row->syncValue();
        }

        void populatePresetChoices()
        {
            for (auto* b : choiceButtons)
                content.removeChildComponent (b);
            choiceButtons.clear();

            const juce::String query = searchEditor != nullptr ? searchEditor->getText().trim().toLowerCase() : juce::String();
            for (size_t i = 0; i < owner.presetList.size(); ++i)
            {
                const auto& entry = owner.presetList[i];
                if (query.isNotEmpty()
                    && ! entry.name.toLowerCase().contains (query)
                    && ! entry.group.toLowerCase().contains (query))
                    continue;
                const bool active = (static_cast<int> (i) == owner.currentPresetIndex);
                const juce::String label = (active ? "* " : "") + entry.name
                                         + (entry.group.isNotEmpty() ? ("  [" + entry.group + "]") : "");
                auto* b = choiceButtons.add (new juce::TextButton (label));
                b->onClick = [this, i]
                {
                    owner.applyPresetAtIndex (static_cast<int> (i));
                    owner.closeOverlay();
                };
                content.addAndMakeVisible (b);
            }
            layoutContent();
            content.repaint();
        }

        void commitNumericEntry()
        {
            if (editors.size() == 2 && (target == -2 || target == -3))
            {
                const int shelf = (target == -2) ? 0 : 1;
                if (owner.commitShelfPairText (shelf, editors[0]->getText(), editors[1]->getText()))
                    owner.closeOverlay();
                else
                {
                    errorLabel = "Enter valid numeric Hz and dB values.";
                    content.repaint();
                }
                return;
            }
            bool anyOk = false;
            for (int idx = 0; idx < editors.size() && idx < static_cast<int> (editorParamIndices.size()); ++idx)
                anyOk = owner.commitValueText (editorParamIndices[static_cast<size_t> (idx)], editors[idx]->getText()) || anyOk;
            if (anyOk)
                owner.closeOverlay();
            else
            {
                errorLabel = "Enter a valid numeric value.";
                content.repaint();
            }
        }

        void commitSavePreset()
        {
            if (editors.isEmpty())
                return;
            const juce::String name = editors[0]->getText().trim();
            if (owner.saveUserPresetDirect (name))
                owner.closeOverlay();
            else
            {
                errorLabel = "Choose a unique preset name (not matching a factory preset).";
                content.repaint();
            }
        }

        void buildHelpPaint()
        {
            const auto* guide = guides::find ("mr-tone-eq");
            helpBlocks.clear();
            if (guide != nullptr)
            {
                helpBlocks.push_back ({ juce::String::fromUTF8 (guide->title.c_str()), true, false });
                helpBlocks.push_back ({ juce::String::fromUTF8 (guide->summary.c_str()), false, true });
                for (const auto& step : guide->steps)
                {
                    helpBlocks.push_back ({ juce::String::fromUTF8 (step.title.c_str()), true, false });
                    helpBlocks.push_back ({ juce::String::fromUTF8 (step.body.c_str()), false, false });
                    if (! step.hint.empty())
                        helpBlocks.push_back ({ "Tip: " + juce::String::fromUTF8 (step.hint.c_str()), false, true });
                }
            }
            else
            {
                helpBlocks.push_back ({ "Mr Tone EQ", true, false });
                helpBlocks.push_back ({ "Drag the teal and violet shelf handles on the combined gold curve. Spectrum scale spans -90 to 0 dBFS. Left axis measures shelf gain.", false, false });
            }

            content.customPaint = [this] (juce::Graphics& g, juce::Rectangle<int> bounds)
            {
                const float w = static_cast<float> (std::max (160, bounds.getWidth() - 16));
                float y = 8.0f;
                for (const auto& blk : helpBlocks)
                {
                    juce::AttributedString as;
                    as.setWordWrap (juce::AttributedString::byWord);
                    as.setLineSpacing (2.0f);
                    as.append (blk.text,
                               font (blk.heading ? 13.5f : 12.0f, blk.heading ? Weight::semibold : Weight::regular),
                               blk.heading ? colour::text : (blk.muted ? colour::textDim : colour::text));
                    juce::TextLayout tl;
                    tl.createLayout (as, w);
                    tl.draw (g, { 8.0f, y, w, tl.getHeight() + 4.0f });
                    y += tl.getHeight() + (blk.heading ? 4.0f : 10.0f);
                }
            };
        }

        [[nodiscard]] juce::Rectangle<int> cardBounds() const noexcept
        {
            const auto full = getLocalBounds().reduced (14, 14);
            const int maxW = std::max (240, full.getWidth());
            const int maxH = std::max (180, full.getHeight());
            int cardW = std::min (maxW, 470);
            int cardH = std::min (maxH, 340);
            if (currentKind == OverlayKind::controlsDrawer) { cardW = std::min (maxW, 560); cardH = std::min (maxH, 300); }
            else if (currentKind == OverlayKind::helpGuide) { cardW = std::min (maxW, 580); cardH = std::min (maxH, 390); }
            else if (currentKind == OverlayKind::lookPicker) { cardW = std::min (maxW, 520); cardH = std::min (maxH, 380); }
            else if (currentKind == OverlayKind::presetPicker) { cardW = std::min (maxW, 520); cardH = std::min (maxH, 360); }
            else if (currentKind == OverlayKind::rangePicker) { cardW = std::min (maxW, 340); cardH = std::min (maxH, 190); }
            else if (currentKind == OverlayKind::deletePreset || currentKind == OverlayKind::savePreset)
            {
                cardW = std::min (maxW, 400);
                cardH = std::min (maxH, 200);
            }
            else if (currentKind == OverlayKind::numericEntry)
            {
                cardW = std::min (maxW, 400);
                cardH = std::min (maxH, std::max (185, 118 + editors.size() * 40));
            }
            return full.withSizeKeepingCentre (cardW, cardH);
        }

        void layoutContent()
        {
            const int cw = std::max (180, viewport.getWidth() - viewport.getScrollBarThickness() - 4);
            int y = 6;
            if (currentKind == OverlayKind::controlsDrawer)
            {
                for (auto* row : sliderRows)
                {
                    row->setBounds (0, y, cw, 34);
                    y += 34;
                }
            }
            else if (currentKind == OverlayKind::presetPicker)
            {
                if (searchEditor != nullptr)
                {
                    searchEditor->setBounds (4, y, cw - 8, 28);
                    y += 36;
                }
                const int cols = cw >= 340 ? 2 : 1;
                const int gap = 6;
                const int bw = (cw - 8 - (cols - 1) * gap) / cols;
                for (int i = 0; i < choiceButtons.size(); ++i)
                {
                    const int col = i % cols;
                    const int row = i / cols;
                    choiceButtons[i]->setBounds (4 + col * (bw + gap), y + row * 34, bw, 28);
                }
                const int rows = (choiceButtons.size() + cols - 1) / cols;
                y += std::max (34, rows * 34 + 6);
            }
            else if (currentKind == OverlayKind::rangePicker || currentKind == OverlayKind::lookPicker)
            {
                const int cols = cw >= 280 ? 2 : 1;
                const int gap = 6;
                const int bw = (cw - 8 - (cols - 1) * gap) / cols;
                for (int i = 0; i < choiceButtons.size(); ++i)
                {
                    const int col = i % cols;
                    const int row = i / cols;
                    choiceButtons[i]->setBounds (4 + col * (bw + gap), y + row * 34, bw, 28);
                }
                const int rows = (choiceButtons.size() + cols - 1) / cols;
                y += std::max (34, rows * 34 + 6);
            }
            else if (currentKind == OverlayKind::numericEntry)
            {
                for (int i = 0; i < editors.size(); ++i)
                {
                    editors[i]->setBounds (cw - 140, y, 134, 28);
                    y += 36;
                }
                y += 8;
                int bx = cw - 6;
                for (int i = actionButtons.size() - 1; i >= 0; --i)
                {
                    bx -= 92;
                    actionButtons[i]->setBounds (bx, y, 90, 28);
                    bx -= 8;
                }
                y += 40;
            }
            else if (currentKind == OverlayKind::savePreset)
            {
                y += 4;
                if (! editors.isEmpty())
                {
                    editors[0]->setBounds (8, y, cw - 16, 28);
                    y += 40;
                }
                if (! actionButtons.isEmpty())
                {
                    actionButtons[0]->setBounds (cw - 120, y, 112, 28);
                    y += 40;
                }
            }
            else if (currentKind == OverlayKind::deletePreset)
            {
                y += 46;
                int bx = cw - 8;
                for (int i = actionButtons.size() - 1; i >= 0; --i)
                {
                    bx -= 114;
                    actionButtons[i]->setBounds (bx, y, 110, 28);
                    bx -= 8;
                }
                y += 38;
            }
            else if (currentKind == OverlayKind::helpGuide)
            {
                const float w = static_cast<float> (std::max (160, cw - 16));
                float hy = 8.0f;
                for (const auto& blk : helpBlocks)
                {
                    juce::AttributedString as;
                    as.setWordWrap (juce::AttributedString::byWord);
                    as.setLineSpacing (2.0f);
                    as.append (blk.text, font (blk.heading ? 13.5f : 12.0f, blk.heading ? Weight::semibold : Weight::regular), colour::text);
                    juce::TextLayout tl;
                    tl.createLayout (as, w);
                    hy += tl.getHeight() + (blk.heading ? 4.0f : 10.0f);
                }
                y = juce::roundToInt (hy) + 12;
            }
            content.setSize (cw, std::max (viewport.getHeight(), y));
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::canvas.withAlpha (0.64f));
            g.fillRect (getLocalBounds());

            const auto card = cardBounds().toFloat();
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, 11.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card.reduced (0.5f), 11.0f, 1.4f);

            const auto hdr = cardBounds().reduced (14, 10).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (14.5f, Weight::semibold));
            g.drawText (titleText, hdr.withTrimmedRight (76), juce::Justification::centredLeft, true);

            g.setColour (colour::hairline);
            g.fillRect (cardBounds().getX() + 12, cardBounds().getY() + 44, cardBounds().getWidth() - 24, 1);

            if (currentKind == OverlayKind::numericEntry)
            {
                const auto body = viewport.getBounds();
                int y = body.getY() + 6 - viewport.getViewPositionY();
                g.setColour (colour::text);
                g.setFont (font (12.5f, Weight::medium));
                for (int idx : editorParamIndices)
                {
                    const juce::String unit = (idx == dsp::mrToneEq::lowFreqIndex || idx == dsp::mrToneEq::highFreqIndex) ? " (Hz)" : " (dB)";
                    g.drawText (juce::String (kParamUiLabels[static_cast<size_t> (idx)]) + unit,
                                body.getX() + 6, y, body.getWidth() - 156, 28, juce::Justification::centredLeft, true);
                    y += 36;
                }
            }
            else if (currentKind == OverlayKind::deletePreset)
            {
                const auto body = viewport.getBounds();
                g.setColour (colour::text);
                g.setFont (font (12.5f, Weight::regular));
                g.drawFittedText ("Remove user preset \"" + owner.loadedPresetName + "\" from your library?",
                                  body.reduced (8, 8).removeFromTop (36), juce::Justification::centredLeft, 2);
            }

            if (errorLabel.isNotEmpty())
            {
                g.setColour (colour::danger);
                g.setFont (font (11.5f, Weight::medium));
                g.drawText (errorLabel, cardBounds().reduced (14, 6).removeFromBottom (18), juce::Justification::centredLeft, true);
            }
        }

        void resized() override
        {
            const auto card = cardBounds();
            auto hdr = card.reduced (14, 10).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (64));
            const auto body = card.reduced (12, 10).withTrimmedTop (42);
            viewport.setBounds (body);
            layoutContent();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! cardBounds().contains (e.getPosition()))
                owner.closeOverlay();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.closeOverlay();
                return true;
            }
            return false;
        }

        struct HelpBlock
        {
            juce::String text;
            bool heading = false;
            bool muted = false;
        };

        MrToneEqView& owner;
        OverlayKind currentKind = OverlayKind::none;
        int target = -1;
        juce::String titleText;
        juce::String errorLabel;
        juce::TextButton closeBtn;
        juce::Viewport viewport;
        ScrollContent content;
        juce::OwnedArray<ParamSliderRow> sliderRows;
        juce::OwnedArray<juce::TextButton> choiceButtons;
        juce::OwnedArray<juce::TextButton> actionButtons;
        juce::OwnedArray<juce::TextEditor> editors;
        std::vector<int> editorParamIndices;
        std::unique_ptr<juce::TextEditor> searchEditor;
        std::vector<HelpBlock> helpBlocks;
    };

    // =========================================================================
    // MrToneEqView construction & lifecycle
    // =========================================================================
    MrToneEqView::MrToneEqView (Studio& s, model::Id id)
        : studio (s), effectId (id), tapSnapshot (std::make_unique<dsp::mrToneEq::AnalysisSnapshot>())
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        setTitle ("Mr Tone EQ");

        // Header controls
        identityBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::identity, "Choose Look");
        identityBtn->setTooltip ("Mr Tone EQ (click to choose Look)");
        identityBtn->onClick = [this] { openOverlay (OverlayKind::lookPicker); };
        addAndMakeVisible (*identityBtn);

        prevPresetBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::prevPreset, "Previous preset");
        prevPresetBtn->setTooltip ("Previous preset");
        prevPresetBtn->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetBtn);

        presetBtn = std::make_unique<PresetSelectorButton> (*this);
        presetBtn->setTooltip ("Search and browse presets across Default, factory, and saved user presets");
        presetBtn->onClick = [this] { openOverlay (OverlayKind::presetPicker); };
        addAndMakeVisible (*presetBtn);

        nextPresetBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::nextPreset, "Next preset");
        nextPresetBtn->setTooltip ("Next preset");
        nextPresetBtn->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetBtn);

        restoreBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::restore, "Restore current preset");
        restoreBtn->setTooltip ("Restore active bank to current preset (preserves the other bank and bypass; Undo supported)");
        restoreBtn->onClick = [this] { restoreActiveBankToPreset(); };
        addAndMakeVisible (*restoreBtn);

        abBtn = std::make_unique<BankToggleButton> (*this);
        addAndMakeVisible (*abBtn);

        copyBankBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::copyBank, "Copy bank");
        copyBankBtn->setTooltip ("Copy active A/B bank into the other bank");
        copyBankBtn->onClick = [this] { copyActiveBankToOther(); };
        addAndMakeVisible (*copyBankBtn);

        activeBtn = std::make_unique<ActiveSwitchButton> (*this);
        activeBtn->onClick = [this] { toggleActiveBypass(); };
        addAndMakeVisible (*activeBtn);

        // Response toolbar controls
        compareBtn = std::make_unique<ToolbarToggleButton> (*this, ToolbarToggleButton::Role::compare, "Compare other bank");
        compareBtn->setTooltip ("Overlay the other A/B bank's combined shelf response without altering audio");
        compareBtn->onClick = [this] { setCompare (! compareOtherBank); };
        addAndMakeVisible (*compareBtn);

        preBtn = std::make_unique<ToolbarToggleButton> (*this, ToolbarToggleButton::Role::pre, "Pre spectrum");
        preBtn->setTooltip ("Show pre-EQ input FFT spectrum (-90 to 0 dBFS)");
        preBtn->onClick = [this] { setShowPre (! showPre); };
        addAndMakeVisible (*preBtn);

        postBtn = std::make_unique<ToolbarToggleButton> (*this, ToolbarToggleButton::Role::post, "Post spectrum");
        postBtn->setTooltip ("Show post-transformer output FFT spectrum (-90 to 0 dBFS)");
        postBtn->onClick = [this] { setShowPost (! showPost); };
        addAndMakeVisible (*postBtn);

        holdBtn = std::make_unique<ToolbarToggleButton> (*this, ToolbarToggleButton::Role::hold, "Hold analyzer");
        holdBtn->setTooltip ("Freeze spectrum and peak meters while EQ controls and audio stay live");
        holdBtn->onClick = [this] { setHold (! holdActive); };
        addAndMakeVisible (*holdBtn);

        rangeBtn = std::make_unique<ToolbarToggleButton> (*this, ToolbarToggleButton::Role::range, "Graph range");
        rangeBtn->setTooltip ("Select vertical dB scale (+/-6, +/-12, +/-18, or +/-24 dB)");
        rangeBtn->onClick = [this] { openOverlay (OverlayKind::rangePicker); };
        addAndMakeVisible (*rangeBtn);

        // Two shelf handles on the plot
        for (int k = 0; k < 2; ++k)
        {
            shelfNodes[static_cast<size_t> (k)] = std::make_unique<ShelfNodeHandle> (*this, k);
            addAndMakeVisible (*shelfNodes[static_cast<size_t> (k)]);
        }

        // Six rotary dials & clickable exact-entry readouts
        for (int i = 0; i < numParams; ++i)
        {
            const auto ui = static_cast<size_t> (i);
            dials[ui] = std::make_unique<DialControl> (*this, i);
            addAndMakeVisible (*dials[ui]);
            readouts[ui] = std::make_unique<ReadoutPillButton> (*this, i);
            readouts[ui]->onClick = [this, i] { openOverlay (OverlayKind::numericEntry, i); };
            addAndMakeVisible (*readouts[ui]);
        }

        // Footer controls
        controlsBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::controls, "Controls");
        controlsBtn->setTooltip ("Open scrollable all-controls drawer (6 parameters)");
        controlsBtn->onClick = [this] { setControlsDrawerOpen (activeOverlay != OverlayKind::controlsDrawer); };
        addAndMakeVisible (*controlsBtn);

        initBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::init, "Init");
        initBtn->setTooltip ("Reset active bank to flat Default (0 dB, 100 Hz, 6.00 kHz, 0 dB, 0 dB, 0 dB)");
        initBtn->onClick = [this] { resetBankToInit(); };
        addAndMakeVisible (*initBtn);

        saveBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::save, "Save");
        saveBtn->setTooltip ("Save current six controls as a user preset");
        saveBtn->onClick = [this] { openOverlay (OverlayKind::savePreset); };
        addAndMakeVisible (*saveBtn);

        deleteBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::del, "Delete");
        deleteBtn->setTooltip ("Delete the selected user preset (factory presets are protected)");
        deleteBtn->onClick = [this]
        {
            if (canDeleteCurrentPreset())
                openOverlay (OverlayKind::deletePreset);
        };
        addAndMakeVisible (*deleteBtn);

        helpBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::help, "Help");
        helpBtn->setTooltip ("Open Mr Tone EQ guide and controls reference (F1)");
        helpBtn->onClick = [this] { openOverlay (OverlayKind::helpGuide); };
        addAndMakeVisible (*helpBtn);

        lookBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::look, "Look");
        lookBtn->setTooltip ("Choose active visual Look (14 built-in + custom JSON Looks)");
        lookBtn->onClick = [this] { openOverlay (OverlayKind::lookPicker); };
        addAndMakeVisible (*lookBtn);

        undoBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::undo, "Undo");
        undoBtn->setTooltip ("Undo last edit (Ctrl+Z)");
        undoBtn->onClick = [this] { studio.undo(); };
        addAndMakeVisible (*undoBtn);

        redoBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::redo, "Redo");
        redoBtn->setTooltip ("Redo edit (Ctrl+Shift+Z)");
        redoBtn->onClick = [this] { studio.redo(); };
        addAndMakeVisible (*redoBtn);

        zoomBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::zoom, "Zoom");
        zoomBtn->setTooltip ("Editor scale (50% - 200%)");
        zoomBtn->onClick = [this] { showZoomMenu (zoomBtn->getScreenBounds().getBottomLeft()); };
        addAndMakeVisible (*zoomBtn);

        resizeGrip = std::make_unique<ResizeGripControl> (*this);
        addAndMakeVisible (*resizeGrip);

        // Owner-contained overlay added LAST so it always paints above all controls
        overlay = std::make_unique<OwnerOverlay> (*this);
        overlay->setVisible (false);
        addChildComponent (*overlay);

        // Deterministic keyboard tab order
        int order = 1;
        identityBtn->setExplicitFocusOrder (order++);
        prevPresetBtn->setExplicitFocusOrder (order++);
        presetBtn->setExplicitFocusOrder (order++);
        nextPresetBtn->setExplicitFocusOrder (order++);
        restoreBtn->setExplicitFocusOrder (order++);
        abBtn->setExplicitFocusOrder (order++);
        copyBankBtn->setExplicitFocusOrder (order++);
        activeBtn->setExplicitFocusOrder (order++);
        compareBtn->setExplicitFocusOrder (order++);
        preBtn->setExplicitFocusOrder (order++);
        postBtn->setExplicitFocusOrder (order++);
        holdBtn->setExplicitFocusOrder (order++);
        rangeBtn->setExplicitFocusOrder (order++);
        shelfNodes[0]->setExplicitFocusOrder (order++);
        shelfNodes[1]->setExplicitFocusOrder (order++);
        for (int idx : kVisualOrder)
        {
            dials[static_cast<size_t> (idx)]->setExplicitFocusOrder (order++);
            readouts[static_cast<size_t> (idx)]->setExplicitFocusOrder (order++);
        }
        controlsBtn->setExplicitFocusOrder (order++);
        initBtn->setExplicitFocusOrder (order++);
        saveBtn->setExplicitFocusOrder (order++);
        deleteBtn->setExplicitFocusOrder (order++);
        helpBtn->setExplicitFocusOrder (order++);
        lookBtn->setExplicitFocusOrder (order++);
        undoBtn->setExplicitFocusOrder (order++);
        redoBtn->setExplicitFocusOrder (order++);
        zoomBtn->setExplicitFocusOrder (order++);
        resizeGrip->setExplicitFocusOrder (order++);

        reloadPresets();
        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();
        syncAnalysisSubscription();
        updateTimerCadence();
    }

    MrToneEqView::~MrToneEqView()
    {
        closeNodeDragGesture (false);
        for (auto& d : dials)
            if (d != nullptr)
                d->closeGesture();
        stopTimer();
        releaseAnalysisSubscription();
        studio.removeListener (this);
    }

    // =========================================================================
    // Theme-token colour helpers (ZERO hardcoded literals)
    // =========================================================================
    juce::Colour MrToneEqView::lowShelfColour() const noexcept
    {
        const auto base = colour::band4.interpolatedWith (colour::band5, 0.45f);
        return ensureContrastAgainst (base, colour::canvas, 4.5);
    }

    juce::Colour MrToneEqView::highShelfColour() const noexcept
    {
        const auto base = colour::band2.interpolatedWith (colour::band7, 0.22f);
        return ensureContrastAgainst (base, colour::canvas, 4.5);
    }

    juce::Colour MrToneEqView::sumGoldColour() const noexcept
    {
        const bool dark = currentLook().dark;
        const auto base = dark ? colour::band6.interpolatedWith (colour::text, 0.16f) : colour::band6;
        return ensureContrastAgainst (base, colour::canvas, 4.5);
    }

    juce::Colour MrToneEqView::compareBlueColour() const noexcept
    {
        const bool dark = currentLook().dark;
        const auto base = dark ? colour::band3.interpolatedWith (colour::text, 0.28f) : colour::band3;
        return ensureContrastAgainst (base, colour::canvas, 4.5);
    }

    juce::Colour MrToneEqView::paramToneColour (int paramIndex) const noexcept
    {
        switch (paramIndex)
        {
            case dsp::mrToneEq::lowGainIndex:
            case dsp::mrToneEq::lowFreqIndex:
                return lowShelfColour();
            case dsp::mrToneEq::highFreqIndex:
            case dsp::mrToneEq::highGainIndex:
                return highShelfColour();
            case dsp::mrToneEq::inputIndex:
                return sumGoldColour();
            case dsp::mrToneEq::outputIndex:
                return ensureContrastAgainst (colour::accent, colour::canvas, 4.5);
            default:
                return colour::accent;
        }
    }

    juce::Colour MrToneEqView::cardHairlineColour() const noexcept
    {
        return colour::raised.interpolatedWith (colour::text, 0.19f);
    }

    juce::Colour MrToneEqView::cardStrokeColour() const noexcept
    {
        return colour::raised.interpolatedWith (colour::text, 0.27f);
    }

    // =========================================================================
    // Model, Bank, Preset & Automation Synchronization
    // =========================================================================
    model::Effect* MrToneEqView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrToneEqView::effect() const { return studio.project().findEffect (effectId); }

    int MrToneEqView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrToneEqView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrToneEqView::writeParam (int paramIndex, float value, bool checkpoint)
    {
        const auto i = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        const float clamped = std::clamp (value, kParamMins[i], kParamMaxs[i]);
        cachedParams[i] = clamped;
        bankParams[static_cast<size_t> (activeBank)][i] = clamped;
        edit ([i, clamped] (model::Effect& e) { e.params[kParamIds[i]] = clamped; }, checkpoint);
    }

    void MrToneEqView::writeParamPair (int idxA, float valA, int idxB, float valB, bool checkpoint)
    {
        const auto a = static_cast<size_t> (std::clamp (idxA, 0, numParams - 1));
        const auto b = static_cast<size_t> (std::clamp (idxB, 0, numParams - 1));
        const float ca = std::clamp (valA, kParamMins[a], kParamMaxs[a]);
        const float cb = std::clamp (valB, kParamMins[b], kParamMaxs[b]);
        cachedParams[a] = ca;
        cachedParams[b] = cb;
        bankParams[static_cast<size_t> (activeBank)][a] = ca;
        bankParams[static_cast<size_t> (activeBank)][b] = cb;
        edit ([a, ca, b, cb] (model::Effect& e)
        {
            e.params[kParamIds[a]] = ca;
            e.params[kParamIds[b]] = cb;
        }, checkpoint);
    }

    void MrToneEqView::stepParamByKey (int paramIndex, int delta, bool fine)
    {
        const auto i = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        const double inc = kParamSteps[i] * (fine ? 1.0 : 5.0);
        const float next = static_cast<float> (snapParamStep (paramIndex, static_cast<double> (cachedParams[i]) + inc * static_cast<double> (delta)));
        writeParam (paramIndex, next, true);
    }

    void MrToneEqView::toggleActiveBypass()
    {
        edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true);
    }

    void MrToneEqView::ensureRangeKeepsHandlesReachable()
    {
        if (plotRangeDb > 6)
            return;
        auto needsExpand = [this] (const std::array<float, numParams>& vals) noexcept -> bool
        {
            if (std::max (std::abs (vals[dsp::mrToneEq::lowGainIndex]), std::abs (vals[dsp::mrToneEq::highGainIndex])) > 10.0f)
                return true;
            for (int k = 0; k < 2; ++k)
            {
                const auto p = shelfHandleLogicalPos (k, vals, plotRangeDb);
                if (p.y < kPlotTop + 4.0f || p.y > kPlotBottom - 4.0f)
                    return true;
            }
            return false;
        };
        if (needsExpand (cachedParams) || (compareOtherBank && needsExpand (bankParams[static_cast<size_t> (1 - activeBank)])))
            plotRangeDb = 12;
    }

    void MrToneEqView::reloadPresets()
    {
        presetList.clear();
        {
            PresetEntry def;
            def.id = "default";
            def.name = "Default";
            def.group = "Factory";
            def.values = kParamDefaults;
            def.isFactory = true;
            presetList.push_back (std::move (def));
        }

        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
        for (const auto& bp : dsp::builtInPresets (dsp::EffectType::mrToneEq))
        {
            PresetEntry pe;
            pe.id = juce::String::fromUTF8 (bp.id.c_str());
            pe.name = juce::String::fromUTF8 (bp.name.c_str());
            pe.group = juce::String::fromUTF8 (bp.group.c_str());
            pe.isFactory = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrToneEq, bp);
            for (size_t i = 0; i < specs.size() && i < vals.size() && i < pe.values.size(); ++i)
                pe.values[i] = vals[i];
            presetList.push_back (std::move (pe));
        }

        for (const auto& up : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrToneEq))
        {
            PresetEntry pe;
            pe.id = "user:" + up.name;
            pe.name = up.name;
            pe.group = "Yours";
            pe.isFactory = false;
            pe.file = up.file;
            const auto vals = effectPresets::valuesFor (up);
            for (size_t i = 0; i < specs.size() && i < vals.size() && i < pe.values.size(); ++i)
                pe.values[i] = vals[i];
            presetList.push_back (std::move (pe));
        }
    }

    void MrToneEqView::applyPresetAtIndex (int index)
    {
        if (presetList.empty())
            return;
        const int n = static_cast<int> (presetList.size());
        const int wrapped = ((index % n) + n) % n;
        const auto& entry = presetList[static_cast<size_t> (wrapped)];
        currentPresetIndex = wrapped;
        loadedPresetName = entry.name;
        loadedPresetBaseline = entry.values;
        loadedPresetIsUser = ! entry.isFactory;
        loadedPresetFile = entry.file;
        bankParams[static_cast<size_t> (activeBank)] = entry.values;
        bankInitialised[static_cast<size_t> (activeBank)] = true;
        edit ([&entry] (model::Effect& e)
        {
            for (size_t i = 0; i < numParams; ++i)
                e.params[kParamIds[i]] = entry.values[i];
        }, true);
    }

    void MrToneEqView::stepPreset (int delta)
    {
        reloadPresets();
        if (presetList.empty())
            return;
        const int next = currentPresetIndex < 0 ? (delta >= 0 ? 0 : static_cast<int> (presetList.size()) - 1)
                                                : (currentPresetIndex + delta);
        applyPresetAtIndex (next);
    }

    bool MrToneEqView::applyFactoryPresetById (const std::string& presetId)
    {
        reloadPresets();
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            if (presetList[i].id == juce::String (presetId))
            {
                applyPresetAtIndex (static_cast<int> (i));
                return true;
            }
        }
        return false;
    }

    void MrToneEqView::selectBank (int bankIndex)
    {
        const int next = std::clamp (bankIndex, 0, 1);
        if (next == activeBank)
            return;
        if (const auto* e = effect())
        {
            syncBankSnapshot (*e);
            activeBank = next;
            if (! bankInitialised[static_cast<size_t> (activeBank)])
            {
                bankParams[static_cast<size_t> (activeBank)] = kParamDefaults;
                bankInitialised[static_cast<size_t> (activeBank)] = true;
            }
            const auto targetVals = bankParams[static_cast<size_t> (activeBank)];
            edit ([&targetVals] (model::Effect& fx)
            {
                for (size_t i = 0; i < numParams; ++i)
                    fx.params[kParamIds[i]] = targetVals[i];
            }, true);
        }
    }

    void MrToneEqView::copyActiveBankToOther()
    {
        const int other = 1 - activeBank;
        if (const auto* e = effect())
        {
            syncBankSnapshot (*e);
            bankParams[static_cast<size_t> (other)] = bankParams[static_cast<size_t> (activeBank)];
            bankInitialised[static_cast<size_t> (other)] = true;
            invalidateCurveCache();
            repaint();
        }
    }

    void MrToneEqView::restoreActiveBankToPreset()
    {
        const auto baseline = loadedPresetBaseline;
        bankParams[static_cast<size_t> (activeBank)] = baseline;
        bankInitialised[static_cast<size_t> (activeBank)] = true;
        edit ([&baseline] (model::Effect& e)
        {
            for (size_t i = 0; i < numParams; ++i)
                e.params[kParamIds[i]] = baseline[i];
        }, true);
    }

    void MrToneEqView::resetBankToInit()
    {
        applyPresetAtIndex (0);
    }

    bool MrToneEqView::saveUserPresetDirect (const juce::String& name)
    {
        const juce::String trimmed = name.trim();
        if (trimmed.isEmpty() || trimmed.length() > 24)
            return false;
        reloadPresets();
        for (const auto& entry : presetList)
            if (entry.isFactory && entry.name.equalsIgnoreCase (trimmed))
                return false;

        effectPresets::UserPreset up;
        up.type = dsp::EffectType::mrToneEq;
        up.name = trimmed;
        for (size_t i = 0; i < numParams; ++i)
            up.params[kParamIds[i]] = cachedParams[i];

        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrToneEq);
        if (effectPresets::save (folder, up).failed())
            return false;

        reloadPresets();
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            if (! presetList[i].isFactory && presetList[i].name.equalsIgnoreCase (trimmed))
            {
                currentPresetIndex = static_cast<int> (i);
                loadedPresetName = presetList[i].name;
                loadedPresetBaseline = presetList[i].values;
                loadedPresetIsUser = true;
                loadedPresetFile = presetList[i].file;
                break;
            }
        }
        studio.saveBrowserLibrary();
        refresh();
        return true;
    }

    bool MrToneEqView::deleteCurrentUserPresetDirect()
    {
        if (! canDeleteCurrentPreset())
            return false;
        if (loadedPresetFile.existsAsFile())
            (void) loadedPresetFile.deleteFile();
        loadedPresetIsUser = false;
        loadedPresetFile = juce::File();
        reloadPresets();
        applyPresetAtIndex (0);
        studio.saveBrowserLibrary();
        return true;
    }

    bool MrToneEqView::canDeleteCurrentPreset() const noexcept
    {
        return loadedPresetIsUser && loadedPresetFile.existsAsFile();
    }

    std::array<float, MrToneEqView::numParams> MrToneEqView::bankValues (int bankIndex) const noexcept
    {
        return bankParams[static_cast<size_t> (std::clamp (bankIndex, 0, 1))];
    }

    juce::String MrToneEqView::currentPresetLabel() const
    {
        const bool dirty = ! paramsMatchArray (cachedParams, loadedPresetBaseline);
        return dirty ? (loadedPresetName + " *") : loadedPresetName;
    }

    void MrToneEqView::syncBankSnapshot (const model::Effect& e)
    {
        for (size_t i = 0; i < numParams; ++i)
        {
            const auto it = e.params.find (kParamIds[i]);
            bankParams[static_cast<size_t> (activeBank)][i] = it != e.params.end()
                ? std::clamp (it->second, kParamMins[i], kParamMaxs[i])
                : kParamDefaults[i];
        }
        bankInitialised[static_cast<size_t> (activeBank)] = true;
    }

    void MrToneEqView::syncPresetMetadata()
    {
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            if (paramsMatchArray (cachedParams, presetList[i].values))
            {
                currentPresetIndex = static_cast<int> (i);
                loadedPresetName = presetList[i].name;
                loadedPresetBaseline = presetList[i].values;
                loadedPresetIsUser = ! presetList[i].isFactory;
                loadedPresetFile = presetList[i].file;
                return;
            }
        }
    }

    void MrToneEqView::setShowPre (bool on)
    {
        if (showPre != on)
        {
            showPre = on;
            if (preBtn != nullptr) preBtn->repaint();
            repaint();
        }
    }

    void MrToneEqView::setShowPost (bool on)
    {
        if (showPost != on)
        {
            showPost = on;
            if (postBtn != nullptr) postBtn->repaint();
            repaint();
        }
    }

    void MrToneEqView::setHold (bool on)
    {
        if (holdActive != on)
        {
            holdActive = on;
            if (holdBtn != nullptr) holdBtn->repaint();
            repaint();
        }
    }

    void MrToneEqView::setCompare (bool on)
    {
        if (compareOtherBank != on)
        {
            compareOtherBank = on;
            ensureRangeKeepsHandlesReachable();
            invalidateCurveCache();
            if (compareBtn != nullptr) compareBtn->repaint();
            if (rangeBtn != nullptr) rangeBtn->repaint();
            updateNodeHandleBounds();
            repaint();
        }
    }

    void MrToneEqView::setRangeDb (int range)
    {
        const int clamped = (range <= 6) ? 6 : (range <= 12 ? 12 : (range <= 18 ? 18 : 24));
        plotRangeDb = clamped;
        ensureRangeKeepsHandlesReachable();
        invalidateCurveCache();
        if (rangeBtn != nullptr) rangeBtn->repaint();
        updateNodeHandleBounds();
        repaint();
    }

    void MrToneEqView::setControlsDrawerOpen (bool open)
    {
        if (open)
            openOverlay (OverlayKind::controlsDrawer);
        else if (activeOverlay == OverlayKind::controlsDrawer)
            closeOverlay();
    }

    void MrToneEqView::openOverlay (OverlayKind kind, int targetParam)
    {
        if (kind == OverlayKind::none)
        {
            closeOverlay();
            return;
        }
        if (kind == OverlayKind::presetPicker)
            reloadPresets();
        activeOverlay = kind;
        overlayTargetParam = targetParam;
        if (overlay != nullptr)
        {
            overlay->setBounds (getLocalBounds());
            overlay->setVisible (true);
            overlay->toFront (true);
            overlay->rebuild (kind, targetParam);
        }
        if (controlsBtn != nullptr)
            controlsBtn->repaint();
        repaint();
    }

    void MrToneEqView::closeOverlay()
    {
        activeOverlay = OverlayKind::none;
        overlayTargetParam = -1;
        if (overlay != nullptr)
            overlay->setVisible (false);
        if (controlsBtn != nullptr)
            controlsBtn->repaint();
        repaint();
    }

    juce::Rectangle<int> MrToneEqView::activeOverlayBounds() const noexcept
    {
        if (overlay == nullptr || ! overlay->isVisible())
            return {};
        return overlay->cardBounds();
    }

    bool MrToneEqView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return false;
        const auto parsed = parseParamText (paramIndex, text);
        if (! parsed.has_value())
            return false;
        writeParam (paramIndex, static_cast<float> (*parsed), true);
        return true;
    }

    bool MrToneEqView::commitShelfPairText (int shelfIndex, const juce::String& freqText, const juce::String& gainText)
    {
        const int freqIdx = shelfIndex == 0 ? dsp::mrToneEq::lowFreqIndex : dsp::mrToneEq::highFreqIndex;
        const int gainIdx = shelfIndex == 0 ? dsp::mrToneEq::lowGainIndex : dsp::mrToneEq::highGainIndex;
        const auto pf = parseParamText (freqIdx, freqText);
        const auto pg = parseParamText (gainIdx, gainText);
        if (! pf.has_value() || ! pg.has_value())
            return false;
        writeParamPair (freqIdx, static_cast<float> (*pf), gainIdx, static_cast<float> (*pg), true);
        return true;
    }

    void MrToneEqView::beginNodeDrag (int shelfIndex)
    {
        if (dragShelf >= 0)
            closeNodeDragGesture (false);
        dragShelf = std::clamp (shelfIndex, 0, 1);
        dragGestureOpen = false;
        dragGestureChannel = channel();
        dragStartRangeDb = plotRangeDb;
        dragStartParams = cachedParams;
        hoverVisible = false;
    }

    void MrToneEqView::updateNodeDragLogical (int shelfIndex, float logicalX, float logicalY)
    {
        if (dragShelf != shelfIndex)
            return;
        const int freqIdx = shelfIndex == 0 ? dsp::mrToneEq::lowFreqIndex : dsp::mrToneEq::highFreqIndex;
        const int gainIdx = shelfIndex == 0 ? dsp::mrToneEq::lowGainIndex : dsp::mrToneEq::highGainIndex;

        if (! dragGestureOpen)
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                      effectId, kParamIds[static_cast<size_t> (freqIdx)], true);
            studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                      effectId, kParamIds[static_cast<size_t> (gainIdx)], true);
            dragGestureOpen = true;
        }

        const double targetFreq = snapParamStep (freqIdx, logicalXToFreq (logicalX));
        const double desiredCombinedDb = logicalYToGain (logicalY, dragStartRangeDb);
        const double solvedGain = snapParamStep (gainIdx, solveShelfGainForTargetCombined (shelfIndex, targetFreq, desiredCombinedDb, dragStartParams));
        writeParamPair (freqIdx, static_cast<float> (targetFreq), gainIdx, static_cast<float> (solvedGain), false);
    }

    void MrToneEqView::endNodeDrag (bool cancel)
    {
        closeNodeDragGesture (cancel);
    }

    void MrToneEqView::closeNodeDragGesture (bool cancel)
    {
        if (dragShelf < 0)
            return;
        const int shelf = dragShelf;
        const int freqIdx = shelf == 0 ? dsp::mrToneEq::lowFreqIndex : dsp::mrToneEq::highFreqIndex;
        const int gainIdx = shelf == 0 ? dsp::mrToneEq::lowGainIndex : dsp::mrToneEq::highGainIndex;

        if (cancel && dragGestureOpen)
            writeParamPair (freqIdx, dragStartParams[static_cast<size_t> (freqIdx)],
                            gainIdx, dragStartParams[static_cast<size_t> (gainIdx)], false);

        if (dragGestureOpen)
        {
            studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                      effectId, kParamIds[static_cast<size_t> (freqIdx)], false);
            studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                      effectId, kParamIds[static_cast<size_t> (gainIdx)], false);
            dragGestureOpen = false;
        }
        dragShelf = -1;
        ensureRangeKeepsHandlesReachable();
        invalidateCurveCache();
        updateNodeHandleBounds();
        repaint();
    }

    void MrToneEqView::resetShelfPair (int shelfIndex)
    {
        const int freqIdx = shelfIndex == 0 ? dsp::mrToneEq::lowFreqIndex : dsp::mrToneEq::highFreqIndex;
        const int gainIdx = shelfIndex == 0 ? dsp::mrToneEq::lowGainIndex : dsp::mrToneEq::highGainIndex;
        writeParamPair (freqIdx, kParamDefaults[static_cast<size_t> (freqIdx)],
                        gainIdx, kParamDefaults[static_cast<size_t> (gainIdx)], true);
    }

    void MrToneEqView::setHoverLogicalPointForTest (std::optional<juce::Point<float>> pt)
    {
        if (! pt.has_value())
        {
            hoverVisible = false;
            repaint();
            return;
        }
        const float x = pt->x;
        const float y = pt->y;
        hoverVisible = (x >= kPlotLeft && x <= kPlotRight && y >= kPlotTop && y <= kPlotBottom);
        if (hoverVisible)
        {
            hoverLogicalPt = *pt;
            hoverFreqHz = logicalXToFreq (x);
            hoverCombinedDb = dsp::mrToneEq::shelfMagnitudeDb (hoverFreqHz,
                                                               cachedParams[dsp::mrToneEq::lowFreqIndex],
                                                               cachedParams[dsp::mrToneEq::lowGainIndex],
                                                               cachedParams[dsp::mrToneEq::highFreqIndex],
                                                               cachedParams[dsp::mrToneEq::highGainIndex]);
        }
        repaint();
    }

    juce::String MrToneEqView::hoverProbeText() const
    {
        if (! hoverVisible)
            return {};
        return formatFrequency (hoverFreqHz) + "  " + utf8Middot() + "  " + formatSignedDb (hoverCombinedDb);
    }

    void MrToneEqView::setReducedMotionOverride (std::optional<bool> state)
    {
        reducedMotionOverride = state;
        updateTimerCadence();
    }

    bool MrToneEqView::isReducedMotionActive() const noexcept
    {
        return reducedMotionOverride.has_value() ? *reducedMotionOverride : setup::reducedMotionEnabled();
    }

    void MrToneEqView::feedAnalysisBuffersForTest (const float* preL, const float* preR,
                                                   const float* postL, const float* postR,
                                                   int numSamples, double sampleRate)
    {
        usingTestSpectrum = true;
        if (! holdActive)
            currentSpectrum = analyzeStereoBuffers (preL, preR, postL, postR, numSamples, sampleRate, true, true);
        repaint();
    }

    void MrToneEqView::clearAnalysisForTest()
    {
        usingTestSpectrum = false;
        currentSpectrum = SpectrumFrame {};
        repaint();
    }

    void MrToneEqView::triggerTimerTickForTest()
    {
        timerCallback();
    }

    void MrToneEqView::showZoomMenu (juce::Point<int> screenPos)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f })
        {
            const int pctInt = juce::roundToInt (pct * 100.0f);
            menu.addItem (juce::String (pctInt) + "%", true, std::abs (cur - pct) < 0.03f,
                          [this, pct] { if (onScaleRequested) onScaleRequested (pct); });
        }
        menu.addSeparator();
        menu.addItem ("Reset to 100%", true, false,
                      [this] { if (onScaleRequested) onScaleRequested (defaultScale); });
        menu.addItem ("Save current size as default", true, false,
                      [cur] { MrToneEqView::saveDefaultScale (cur); });
        menu.addItem ("Reset saved default size", true, false,
                      [this]
                      {
                          MrToneEqView::resetDefaultScale();
                          if (onScaleRequested)
                              onScaleRequested (defaultScale);
                      });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 }));
    }

    void MrToneEqView::applyLookSelection (const std::string& lookId)
    {
        if (auto* tm = ThemeManager::globalInstance())
        {
            (void) tm->applyConfirmedLook (lookId, true);
        }
        else
        {
            ui::applyLook (juce::String (lookId));
            sendLookAndFeelChange();
        }
        repaint();
    }

    void MrToneEqView::projectChanged() { refresh(); }
    void MrToneEqView::libraryChanged() { reloadPresets(); repaint(); }

    void MrToneEqView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        bypassed = e->bypassed;
        for (int i = 0; i < numParams; ++i)
        {
            const auto ui = static_cast<size_t> (i);
            const auto it = e->params.find (kParamIds[ui]);
            const float val = it != e->params.end()
                ? std::clamp (it->second, kParamMins[ui], kParamMaxs[ui])
                : kParamDefaults[ui];
            const bool isDragged = (dials[ui] != nullptr && dials[ui]->dragging)
                                || (dragShelf == 0 && (i == dsp::mrToneEq::lowFreqIndex || i == dsp::mrToneEq::lowGainIndex))
                                || (dragShelf == 1 && (i == dsp::mrToneEq::highFreqIndex || i == dsp::mrToneEq::highGainIndex));
            if (! isDragged)
                cachedParams[ui] = val;
        }

        syncBankSnapshot (*e);
        syncPresetMetadata();
        if (dragShelf < 0)
            ensureRangeKeepsHandlesReachable();

        if (deleteBtn != nullptr)
            deleteBtn->setEnabled (canDeleteCurrentPreset());
        if (undoBtn != nullptr)
            undoBtn->setEnabled (studio.canUndo());
        if (redoBtn != nullptr)
            redoBtn->setEnabled (studio.canRedo());
        if (copyBankBtn != nullptr)
            copyBankBtn->setTooltip (activeBank == 0 ? "Copy Bank A to Bank B" : "Copy Bank B to Bank A");
        for (int i = 0; i < numParams; ++i)
            if (dials[static_cast<size_t> (i)] != nullptr)
                dials[static_cast<size_t> (i)]->refreshAccessibility();
        for (int k = 0; k < 2; ++k)
            if (shelfNodes[static_cast<size_t> (k)] != nullptr)
                shelfNodes[static_cast<size_t> (k)]->refreshAccessibility();

        if (overlay != nullptr && overlay->isVisible() && activeOverlay == OverlayKind::controlsDrawer)
            overlay->syncSliders();

        syncAnalysisSubscription();
        invalidateCurveCache();
        updateNodeHandleBounds();
        repaint();
    }

    void MrToneEqView::updateTimerCadence()
    {
        if (! isShowing())
        {
            if (isTimerRunning())
                stopTimer();
            activeTimerHz = 0;
            return;
        }
        const int targetHz = isReducedMotionActive() ? 5 : 25;
        if (activeTimerHz != targetHz || ! isTimerRunning())
        {
            activeTimerHz = targetHz;
            startTimerHz (targetHz);
        }
    }

    void MrToneEqView::syncAnalysisSubscription()
    {
        const dsp::Effect* liveFx = isShowing() ? studio.player().builtInEffect (effectId) : nullptr;
        if (liveFx == subscribedEffect)
            return;
        releaseAnalysisSubscription();
        if (liveFx != nullptr && liveFx->type() == dsp::EffectType::mrToneEq)
        {
            dsp::mrToneEq::addAnalysisSubscriber (*liveFx);
            subscribedEffect = liveFx;
            lastTapWritePos = 0;
            lastTapGeneration = 0;
        }
    }

    void MrToneEqView::releaseAnalysisSubscription()
    {
        if (subscribedEffect != nullptr)
        {
            dsp::mrToneEq::removeAnalysisSubscriber (*subscribedEffect);
            subscribedEffect = nullptr;
        }
    }

    void MrToneEqView::pollLiveAnalysis()
    {
        if (usingTestSpectrum || holdActive)
            return;

        syncAnalysisSubscription();
        if (bypassed || subscribedEffect == nullptr || tapSnapshot == nullptr)
        {
            if (currentSpectrum.valid)
            {
                currentSpectrum = SpectrumFrame {};
                repaint();
            }
            return;
        }

        const bool gotFrame = dsp::mrToneEq::readAnalysisSnapshot (*subscribedEffect, *tapSnapshot, lastTapWritePos, true);
        if (gotFrame)
        {
            idlePollTicks = 0;
            if (tapSnapshot->generation != lastTapGeneration || std::abs (tapSnapshot->sampleRate - lastTapSampleRate) > 1.0)
            {
                lastTapGeneration = tapSnapshot->generation;
                lastTapSampleRate = tapSnapshot->sampleRate;
                currentSpectrum = SpectrumFrame {};
            }
            lastTapWritePos = tapSnapshot->writePosition;

            const auto fresh = analyzeStereoBuffers (tapSnapshot->preL.data(), tapSnapshot->preR.data(),
                                                     tapSnapshot->postL.data(), tapSnapshot->postR.data(),
                                                     dsp::mrToneEq::analysisFftSize, tapSnapshot->sampleRate,
                                                     showPre, showPost);
            const float pkDbL = std::max (fresh.peakDbL, linearToDbfs (tapSnapshot->peakL));
            const float pkDbR = std::max (fresh.peakDbR, linearToDbfs (tapSnapshot->peakR));
            if (currentSpectrum.valid)
            {
                currentSpectrum.peakDbL = pkDbL >= currentSpectrum.peakDbL ? pkDbL : std::max (pkDbL, currentSpectrum.peakDbL - 1.8f);
                currentSpectrum.peakDbR = pkDbR >= currentSpectrum.peakDbR ? pkDbR : std::max (pkDbR, currentSpectrum.peakDbR - 1.8f);
                for (size_t i = 0; i < currentSpectrum.preDb.size(); ++i)
                {
                    if (showPre)
                        currentSpectrum.preDb[i] = fresh.preDb[i] >= currentSpectrum.preDb[i]
                            ? fresh.preDb[i] : (0.65f * currentSpectrum.preDb[i] + 0.35f * fresh.preDb[i]);
                    if (showPost)
                        currentSpectrum.postDb[i] = fresh.postDb[i] >= currentSpectrum.postDb[i]
                            ? fresh.postDb[i] : (0.65f * currentSpectrum.postDb[i] + 0.35f * fresh.postDb[i]);
                }
                currentSpectrum.sampleRate = fresh.sampleRate;
            }
            else
            {
                currentSpectrum = fresh;
                currentSpectrum.peakDbL = pkDbL;
                currentSpectrum.peakDbR = pkDbR;
            }
            repaint();
        }
        else if (currentSpectrum.valid)
        {
            ++idlePollTicks;
            currentSpectrum.peakDbL -= 3.5f;
            currentSpectrum.peakDbR -= 3.5f;
            if (idlePollTicks > 8 && currentSpectrum.peakDbL < -60.0f && currentSpectrum.peakDbR < -60.0f)
                currentSpectrum = SpectrumFrame {};
            repaint();
        }
    }

    void MrToneEqView::timerCallback()
    {
        updateTimerCadence();

        const int ch = channel();
        bool moved = false;
        if (ch >= 0)
        {
            for (int i = 0; i < numParams; ++i)
            {
                const auto ui = static_cast<size_t> (i);
                const bool isDragged = (dials[ui] != nullptr && dials[ui]->dragging)
                                    || (dragShelf == 0 && (i == dsp::mrToneEq::lowFreqIndex || i == dsp::mrToneEq::lowGainIndex))
                                    || (dragShelf == 1 && (i == dsp::mrToneEq::highFreqIndex || i == dsp::mrToneEq::highGainIndex));
                if (isDragged)
                    continue;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, kParamIds[ui]))
                {
                    if (std::abs (cachedParams[ui] - *v) > 1.0e-4f)
                    {
                        cachedParams[ui] = std::clamp (*v, kParamMins[ui], kParamMaxs[ui]);
                        moved = true;
                    }
                }
            }
        }
        if (moved)
        {
            ensureRangeKeepsHandlesReachable();
            invalidateCurveCache();
            updateNodeHandleBounds();
            if (overlay != nullptr && overlay->isVisible() && activeOverlay == OverlayKind::controlsDrawer)
                overlay->syncSliders();
            repaint();
        }

        pollLiveAnalysis();
    }

    // =========================================================================
    // Layout, Resize, Look & Input Handling
    // =========================================================================
    MrToneEqView::ViewTransform MrToneEqView::computeTransform() const noexcept
    {
        ViewTransform vt;
        const float w = static_cast<float> (std::max (1, getWidth()));
        const float h = static_cast<float> (std::max (1, getHeight()));
        vt.s = std::min (w / static_cast<float> (baseWidth), h / static_cast<float> (baseHeight));
        vt.ox = (w - static_cast<float> (baseWidth) * vt.s) * 0.5f;
        vt.oy = (h - static_cast<float> (baseHeight) * vt.s) * 0.5f;
        return vt;
    }

    void MrToneEqView::updateNodeHandleBounds()
    {
        const auto vt = computeTransform();
        const int side = std::max (20, juce::roundToInt (30.0f * vt.s));
        for (int k = 0; k < 2; ++k)
        {
            if (auto* h = shelfNodes[static_cast<size_t> (k)].get())
            {
                const auto pt = shelfHandleLogicalPos (k, cachedParams, plotRangeDb);
                const float clampedY = std::clamp (pt.y, kPlotTop, kPlotBottom);
                const int cx = juce::roundToInt (vt.px (pt.x));
                const int cy = juce::roundToInt (vt.py (clampedY));
                h->setBounds (juce::Rectangle<int> (side, side).withCentre ({ cx, cy }));
                h->repaint();
            }
        }
    }

    juce::Rectangle<int> MrToneEqView::plotRectPixels() const noexcept
    {
        return computeTransform().rect (kPlotLeft, kPlotTop, kPlotWidth, kPlotHeight);
    }

    juce::Rectangle<int> MrToneEqView::nodeBoundsPixels (int shelfIndex) const noexcept
    {
        const auto idx = static_cast<size_t> (std::clamp (shelfIndex, 0, 1));
        return shelfNodes[idx] != nullptr ? shelfNodes[idx]->getBounds() : juce::Rectangle<int> {};
    }

    juce::Rectangle<int> MrToneEqView::dialBoundsPixels (int paramIndex) const noexcept
    {
        const auto idx = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        return dials[idx] != nullptr ? dials[idx]->getBounds() : juce::Rectangle<int> {};
    }

    juce::Rectangle<int> MrToneEqView::readoutBoundsPixels (int paramIndex) const noexcept
    {
        const auto idx = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        return readouts[idx] != nullptr ? readouts[idx]->getBounds() : juce::Rectangle<int> {};
    }

    void MrToneEqView::resized()
    {
        const auto vt = computeTransform();
        constexpr float hs = 960.0f / 860.0f;

        // Header controls (0, 0, 960, 58)
        identityBtn->setBounds  (vt.rect (11.0f * hs, 8.0f * hs, 200.0f * hs, 37.0f * hs));
        prevPresetBtn->setBounds (vt.rect (216.0f * hs, 10.0f * hs, 34.0f * hs, 33.0f * hs));
        presetBtn->setBounds     (vt.rect (250.0f * hs, 10.0f * hs, 215.0f * hs, 33.0f * hs));
        nextPresetBtn->setBounds (vt.rect (465.0f * hs, 10.0f * hs, 34.0f * hs, 33.0f * hs));
        restoreBtn->setBounds    (vt.rect (506.0f * hs, 10.0f * hs, 34.0f * hs, 33.0f * hs));
        abBtn->setBounds         (vt.rect (561.0f * hs, 10.0f * hs, 72.0f * hs, 33.0f * hs));
        copyBankBtn->setBounds   (vt.rect (640.0f * hs, 10.0f * hs, 65.0f * hs, 33.0f * hs));
        activeBtn->setBounds     (vt.rect (722.0f * hs, 10.0f * hs, 123.0f * hs, 33.0f * hs));

        // EQ Response toolbar
        compareBtn->setBounds (vt.rect (392.0f, 78.0f, 102.0f, 26.0f));
        preBtn->setBounds     (vt.rect (615.0f, 78.0f,  56.0f, 26.0f));
        postBtn->setBounds    (vt.rect (676.0f, 78.0f,  57.0f, 26.0f));
        holdBtn->setBounds    (vt.rect (738.0f, 78.0f,  56.0f, 26.0f));
        rangeBtn->setBounds   (vt.rect (801.0f, 78.0f,  61.0f, 26.0f));

        // Six dials & clickable numeric readouts
        for (int i = 0; i < numParams; ++i)
        {
            const auto ui = static_cast<size_t> (i);
            const float cx = kDialCenterX[ui];
            dials[ui]->setBounds (vt.rect (cx - 42.0f, kDialCenterY - 41.0f, 84.0f, 82.0f));
            readouts[ui]->setBounds (vt.rect (cx - 47.0f, 479.0f, 94.0f, 21.0f));
        }

        // Footer bar (12, 519, 936, 41)
        controlsBtn->setBounds (vt.rect ( 12.0f, 528.0f, 118.0f, 25.0f));
        initBtn->setBounds     (vt.rect (134.0f, 527.0f,  42.0f, 27.0f));
        saveBtn->setBounds     (vt.rect (180.0f, 527.0f,  64.0f, 27.0f));
        deleteBtn->setBounds   (vt.rect (247.0f, 527.0f,  58.0f, 27.0f));
        helpBtn->setBounds     (vt.rect (313.0f, 527.0f,  68.0f, 27.0f));
        lookBtn->setBounds     (vt.rect (390.0f, 527.0f, 172.0f, 27.0f));
        undoBtn->setBounds     (vt.rect (572.0f, 527.0f,  36.0f, 27.0f));
        redoBtn->setBounds     (vt.rect (610.0f, 527.0f,  36.0f, 27.0f));
        zoomBtn->setBounds     (vt.rect (809.0f, 527.0f,  99.0f, 27.0f));
        resizeGrip->setBounds  (vt.rect (914.0f, 527.0f,  34.0f, 27.0f));

        if (overlay != nullptr)
            overlay->setBounds (getLocalBounds());

        invalidateCurveCache();
        updateNodeHandleBounds();
    }

    void MrToneEqView::lookAndFeelChanged()
    {
        invalidateCurveCache();
        repaint();
    }

    void MrToneEqView::visibilityChanged()
    {
        syncAnalysisSubscription();
        updateTimerCadence();
    }

    void MrToneEqView::parentHierarchyChanged()
    {
        syncAnalysisSubscription();
        updateTimerCadence();
    }

    void MrToneEqView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showZoomMenu (e.getScreenPosition());
    }

    void MrToneEqView::mouseMove (const juce::MouseEvent& e)
    {
        if (dragShelf >= 0 || activeOverlay != OverlayKind::none)
        {
            if (hoverVisible)
            {
                hoverVisible = false;
                repaint();
            }
            return;
        }
        const auto vt = computeTransform();
        const float lx = vt.lx (e.position.x);
        const float ly = vt.ly (e.position.y);
        const bool inside = (lx >= kPlotLeft && lx <= kPlotRight && ly >= kPlotTop && ly <= kPlotBottom);
        if (! inside)
        {
            if (hoverVisible)
            {
                hoverVisible = false;
                repaint();
            }
            return;
        }
        hoverVisible = true;
        hoverLogicalPt = { lx, ly };
        hoverFreqHz = logicalXToFreq (lx);
        hoverCombinedDb = dsp::mrToneEq::shelfMagnitudeDb (hoverFreqHz,
                                                           cachedParams[dsp::mrToneEq::lowFreqIndex],
                                                           cachedParams[dsp::mrToneEq::lowGainIndex],
                                                           cachedParams[dsp::mrToneEq::highFreqIndex],
                                                           cachedParams[dsp::mrToneEq::highGainIndex]);
        repaint();
    }

    void MrToneEqView::mouseExit (const juce::MouseEvent&)
    {
        if (hoverVisible)
        {
            hoverVisible = false;
            repaint();
        }
    }

    bool MrToneEqView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey)
        {
            if (dragShelf >= 0)
            {
                closeNodeDragGesture (true);
                return true;
            }
            if (activeOverlay != OverlayKind::none)
            {
                closeOverlay();
                return true;
            }
        }
        if (k == juce::KeyPress::F1Key)
        {
            openOverlay (OverlayKind::helpGuide);
            return true;
        }
        if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z'))
        {
            if (k.getModifiers().isShiftDown())
                studio.redo();
            else
                studio.undo();
            return true;
        }
        return false;
    }

    // =========================================================================
    // Cached Curve Construction & Layered Painting
    // =========================================================================
    void MrToneEqView::ensureCurveCache (const ViewTransform& vt) const
    {
        const auto& otherVals = bankParams[static_cast<size_t> (1 - activeBank)];
        const bool match = ! curveCacheDirty
            && std::abs (cachedOx - vt.ox) < 0.01f
            && std::abs (cachedOy - vt.oy) < 0.01f
            && std::abs (cachedScale - vt.s) < 1.0e-4f
            && cachedRangeDb == plotRangeDb
            && cachedCompareOn == compareOtherBank
            && cachedCurveParams == cachedParams
            && (! compareOtherBank || cachedOtherParams == otherVals);
        if (match)
            return;

        cachedOx = vt.ox;
        cachedOy = vt.oy;
        cachedScale = vt.s;
        cachedRangeDb = plotRangeDb;
        cachedCompareOn = compareOtherBank;
        cachedCurveParams = cachedParams;
        cachedOtherParams = otherVals;
        curveCacheDirty = false;

        cachedLowStroke.clear();
        cachedLowFill.clear();
        cachedHighStroke.clear();
        cachedHighFill.clear();
        cachedSumStroke.clear();
        cachedCompareStroke.clear();

        const float yZeroPx = vt.py (kPlotZeroY);
        const float xLeftPx = vt.px (kPlotLeft);
        const float xRightPx = vt.px (kPlotRight);

        for (int i = 0; i <= curveIntervals; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (curveIntervals);
            const double f = 20.0 * std::pow (1000.0, t);
            const float xPx = vt.px (freqToLogicalX (f));

            const double lowDb = dsp::mrToneEq::shelfMagnitudeDb (f, cachedParams[dsp::mrToneEq::lowFreqIndex],
                                                                  cachedParams[dsp::mrToneEq::lowGainIndex], 6000.0, 0.0);
            const double highDb = dsp::mrToneEq::shelfMagnitudeDb (f, 100.0, 0.0,
                                                                   cachedParams[dsp::mrToneEq::highFreqIndex],
                                                                   cachedParams[dsp::mrToneEq::highGainIndex]);
            const double sumDb = dsp::mrToneEq::shelfMagnitudeDb (f, cachedParams[dsp::mrToneEq::lowFreqIndex],
                                                                  cachedParams[dsp::mrToneEq::lowGainIndex],
                                                                  cachedParams[dsp::mrToneEq::highFreqIndex],
                                                                  cachedParams[dsp::mrToneEq::highGainIndex]);

            const float yLow = vt.py (gainToLogicalY (lowDb, plotRangeDb));
            const float yHigh = vt.py (gainToLogicalY (highDb, plotRangeDb));
            const float ySum = vt.py (gainToLogicalY (sumDb, plotRangeDb));

            if (i == 0)
            {
                cachedLowStroke.startNewSubPath (xPx, yLow);
                cachedHighStroke.startNewSubPath (xPx, yHigh);
                cachedSumStroke.startNewSubPath (xPx, ySum);
            }
            else
            {
                cachedLowStroke.lineTo (xPx, yLow);
                cachedHighStroke.lineTo (xPx, yHigh);
                cachedSumStroke.lineTo (xPx, ySum);
            }

            if (compareOtherBank)
            {
                const double cmpDb = dsp::mrToneEq::shelfMagnitudeDb (f, otherVals[dsp::mrToneEq::lowFreqIndex],
                                                                      otherVals[dsp::mrToneEq::lowGainIndex],
                                                                      otherVals[dsp::mrToneEq::highFreqIndex],
                                                                      otherVals[dsp::mrToneEq::highGainIndex]);
                const float yCmp = vt.py (gainToLogicalY (cmpDb, plotRangeDb));
                if (i == 0)
                    cachedCompareStroke.startNewSubPath (xPx, yCmp);
                else
                    cachedCompareStroke.lineTo (xPx, yCmp);
            }
        }

        cachedLowFill = cachedLowStroke;
        cachedLowFill.lineTo (xRightPx, yZeroPx);
        cachedLowFill.lineTo (xLeftPx, yZeroPx);
        cachedLowFill.closeSubPath();

        cachedHighFill = cachedHighStroke;
        cachedHighFill.lineTo (xRightPx, yZeroPx);
        cachedHighFill.lineTo (xLeftPx, yZeroPx);
        cachedHighFill.closeSubPath();
    }

    void MrToneEqView::paintHeader (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        constexpr float hs = 960.0f / 860.0f;

        // Top header bar fill (y = 2..58)
        g.setColour (colour::raised);
        g.fillRoundedRectangle (vt.rectF (2.0f, 2.0f, 956.0f, 55.0f), 12.0f * s);
        g.fillRect (vt.rectF (2.0f, 42.0f, 956.0f, 16.0f));
        g.setColour (cardHairlineColour());
        g.drawLine (vt.px (3.0f), vt.py (58.0f), vt.px (957.0f), vt.py (58.0f), 1.0f);

        // Identity badge (13, 10, 33, 33 in 860-grid -> scaled by hs)
        const auto badge = vt.rectF (13.0f * hs, 10.0f * hs, 33.0f * hs, 33.0f * hs);
        g.setColour (colour::raised.interpolatedWith (colour::accent, 0.10f));
        g.fillRoundedRectangle (badge, 8.9f * s);
        g.setColour (colour::raised.interpolatedWith (colour::accent, 0.30f));
        g.drawRoundedRectangle (badge.reduced (0.5f), 8.9f * s, 1.0f);
        tabler::draw (g, PluginChrome::familyIcon (dsp::EffectType::mrToneEq),
                      badge.withSizeKeepingCentre (24.5f * s, 24.5f * s), colour::accent, 1.85f);

        // Title + Subtitle
        const bool compact = (s < 0.70f);
        const float titleX = vt.px (55.0f * hs);
        const float titleW = vt.px (210.0f * hs) - titleX;
        g.setColour (colour::text);
        g.setFont (currentLook().editorialHeadings
                       ? displayFont (std::clamp ((compact ? 22.0f : 20.5f) * s, 11.5f, 38.0f))
                       : font (std::clamp ((compact ? 21.0f : 18.6f) * s, 11.0f, 36.0f), Weight::semibold));
        if (compact)
        {
            g.drawText ("Mr Tone EQ", juce::Rectangle<float> (titleX, vt.py (10.0f * hs), titleW, 33.0f * hs * s),
                        juce::Justification::centredLeft, true);
        }
        else
        {
            g.drawText ("Mr Tone EQ", juce::Rectangle<float> (titleX, vt.py (9.0f * hs), titleW, 20.0f * hs * s),
                        juce::Justification::centredLeft, true);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.8f * s, 8.5f, 22.0f), Weight::medium));
            g.drawText (PluginChrome::shortSubtitle (dsp::EffectType::mrToneEq),
                        juce::Rectangle<float> (titleX, vt.py (29.0f * hs), titleW, 15.0f * hs * s),
                        juce::Justification::centredLeft, true);
        }

        // Unified preset pill frame behind < | preset | >
        const auto presetFrame = vt.rectF (216.0f * hs, 10.0f * hs, 283.0f * hs, 33.0f * hs);
        g.setColour (colour::control);
        g.fillRoundedRectangle (presetFrame, 7.8f * s);
        g.setColour (cardStrokeColour());
        g.drawRoundedRectangle (presetFrame.reduced (0.5f), 7.8f * s, 1.0f);

        // Inner preset dividers & header section dividers
        g.setColour (cardHairlineColour());
        g.drawLine (vt.px (250.0f * hs), vt.py (15.0f * hs), vt.px (250.0f * hs), vt.py (38.0f * hs), 1.0f);
        g.drawLine (vt.px (465.0f * hs), vt.py (15.0f * hs), vt.px (465.0f * hs), vt.py (38.0f * hs), 1.0f);
        g.drawLine (vt.px (550.0f * hs), vt.py (13.0f * hs), vt.px (550.0f * hs), vt.py (40.0f * hs), 1.0f);
        g.drawLine (vt.px (716.0f * hs), vt.py (13.0f * hs), vt.px (716.0f * hs), vt.py (40.0f * hs), 1.0f);
    }

    void MrToneEqView::paintResponsePanel (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        const auto card = vt.rectF (12.0f, 69.0f, 936.0f, 275.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (card.reduced (0.5f), 10.0f * s, 1.0f);

        // Section labels & legend
        const float tagSz = std::clamp (10.7f * s, 6.2f, 21.0f);
        const float legSz = std::clamp (12.0f * s, 7.0f, 23.0f);
        g.setColour (colour::textDim);
        g.setFont (font (tagSz, Weight::semibold).withExtraKerningFactor (0.10f));
        g.drawFittedText ("EQ RESPONSE", vt.rect (28.0f, 80.0f, 128.0f, 22.0f), juce::Justification::centredLeft, 1, 0.72f);
        g.drawFittedText ("SPECTRUM", vt.rect (524.0f, 80.0f, 86.0f, 22.0f), juce::Justification::centredLeft, 1, 0.72f);
        g.drawFittedText ("OUT", vt.rect (876.0f, 80.0f, 62.0f, 22.0f), juce::Justification::centred, 1, 0.72f);

        g.setColour (cardHairlineColour());
        g.drawLine (vt.px (512.0f), vt.py (81.0f), vt.px (512.0f), vt.py (101.0f), 1.0f);

        const std::array<std::tuple<float, juce::Colour, const char*>, 3> legend {{
            { 164.0f, lowShelfColour(),  "Low" },
            { 232.0f, highShelfColour(), "High" },
            { 303.0f, sumGoldColour(),   "Sum" }
        }};
        g.setFont (font (legSz, Weight::medium));
        for (const auto& [lx, col, name] : legend)
        {
            g.setColour (col);
            g.drawLine (vt.px (lx), vt.py (91.0f), vt.px (lx + 15.0f), vt.py (91.0f), std::max (1.6f, 2.4f * s));
            g.setColour (colour::text);
            g.drawText (name, vt.rectF (lx + 21.0f, 80.0f, 44.0f, 22.0f), juce::Justification::centredLeft, false);
        }

        // Plot surround box
        const auto plotSurround = vt.rectF (22.0f, 111.0f, 847.0f, 224.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plotSurround, 6.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (plotSurround.reduced (0.5f), 6.0f * s, 1.0f);

        // Frequency grid & labels
        const juce::Colour fineLine = colour::canvas.interpolatedWith (colour::text, 0.109f);
        const juce::Colour majorLine = colour::canvas.interpolatedWith (colour::text, 0.166f);
        const juce::Colour axisLine = colour::canvas.interpolatedWith (colour::text, 0.380f);

        static constexpr std::array<int, 33> kFreqTicks {{
            20, 30, 40, 50, 60, 70, 80, 90, 100, 150, 200, 250, 300, 400, 500, 600, 700, 800, 900,
            1000, 1500, 2000, 2500, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 15000, 20000
        }};
        static constexpr std::array<int, 10> kMajorFreqs {{ 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 }};

        const float yTopPx = vt.py (kPlotTop);
        const float yBotPx = vt.py (kPlotBottom);
        const float xLeftPx = vt.px (kPlotLeft);
        const float xRightPx = vt.px (kPlotRight);

        g.setFont (monoFont (std::clamp (10.8f * s, 7.5f, 20.0f)));
        for (int f : kFreqTicks)
        {
            const bool isMajor = std::find (kMajorFreqs.begin(), kMajorFreqs.end(), f) != kMajorFreqs.end();
            const float xPx = vt.px (freqToLogicalX (static_cast<double> (f)));
            g.setColour (isMajor ? majorLine : fineLine);
            g.drawLine (xPx, yTopPx, xPx, yBotPx, isMajor ? 0.9f : 0.55f);
            if (isMajor)
            {
                const juce::String lbl = f >= 1000 ? (juce::String (f / 1000) + "k") : juce::String (f);
                g.setColour (colour::textDim);
                g.drawText (lbl, juce::Rectangle<float> (xPx - 20.0f * s, vt.py (316.0f), 40.0f * s, 16.0f * s),
                            juce::Justification::centred, false);
            }
        }

        // Gain horizontal grid & dB labels
        g.setFont (monoFont (std::clamp (10.9f * s, 7.5f, 20.0f)));
        for (int i = -4; i <= 4; ++i)
        {
            const double db = static_cast<double> (i * plotRangeDb) / 4.0;
            const float yPx = vt.py (gainToLogicalY (db, plotRangeDb));
            g.setColour (i == 0 ? axisLine : fineLine);
            g.drawLine (xLeftPx, yPx, xRightPx, yPx, i == 0 ? 1.2f : 0.95f);
            if ((i % 2 == 0) || plotRangeDb == 12)
            {
                const int intDb = juce::roundToInt (db);
                const juce::String lbl = (intDb > 0 ? "+" : "") + juce::String (intDb);
                g.setColour (i == 0 ? colour::text : colour::textDim);
                g.drawText (lbl, juce::Rectangle<float> (vt.px (23.0f), yPx - 8.0f * s, 27.0f * s, 16.0f * s),
                            juce::Justification::centredRight, false);
            }
        }

        // Clipped plot curves & FFT layer
        ensureCurveCache (vt);
        {
            juce::Graphics::ScopedSaveState clipGuard (g);
            g.reduceClipRegion (vt.rect (57.0f, 117.0f, 800.0f, 200.0f));

            auto buildSpectrumPath = [&] (const std::array<float, spectrumPoints>& arr) -> juce::Path
            {
                juce::Path p;
                constexpr float stepsF = static_cast<float> (spectrumPoints - 1);
                for (int i = 0; i < spectrumPoints; ++i)
                {
                    const float lx = kPlotLeft + static_cast<float> (i) * kPlotWidth / stepsF;
                    const float db = std::clamp (arr[static_cast<size_t> (i)], -96.0f, 0.0f);
                    const float ly = kPlotBottom - (db + 90.0f) * kPlotHeight / 90.0f;
                    if (i == 0)
                        p.startNewSubPath (vt.px (lx), vt.py (ly));
                    else
                        p.lineTo (vt.px (lx), vt.py (ly));
                }
                return p;
            };

            if (currentSpectrum.valid)
            {
                if (showPost)
                {
                    auto postPath = buildSpectrumPath (currentSpectrum.postDb);
                    auto postFill = postPath;
                    postFill.lineTo (xRightPx, yBotPx);
                    postFill.lineTo (xLeftPx, yBotPx);
                    postFill.closeSubPath();

                    const juce::Colour fftTop = colour::canvas.interpolatedWith (colour::text, 0.82f).interpolatedWith (lowShelfColour(), 0.16f);
                    const juce::Colour fftBot = colour::canvas.interpolatedWith (compareBlueColour(), 0.35f);
                    juce::ColourGradient fftGrad (fftTop.withAlpha (0.34f), xLeftPx, yTopPx,
                                                  fftBot.withAlpha (0.04f), xLeftPx, yBotPx, false);
                    g.setGradientFill (fftGrad);
                    g.fillPath (postFill);

                    g.setColour (colour::canvas.interpolatedWith (colour::text, 0.58f));
                    g.strokePath (postPath, juce::PathStrokeType (std::max (0.85f, 1.08f * s)));
                }

                if (showPre)
                {
                    auto prePath = buildSpectrumPath (currentSpectrum.preDb);
                    const juce::Colour preCol = colour::canvas.interpolatedWith (compareBlueColour(), showPost ? 0.62f : 0.86f);
                    g.setColour (preCol);
                    if (showPost)
                    {
                        const float dashes[2] { 3.0f * s, 3.0f * s };
                        juce::Path dashed;
                        juce::PathStrokeType (std::max (0.85f, 1.0f * s)).createDashedStroke (dashed, prePath, dashes, 2);
                        g.fillPath (dashed);
                    }
                    else
                    {
                        g.strokePath (prePath, juce::PathStrokeType (std::max (0.9f, 1.15f * s)));
                    }
                }
            }

            // Shelf fills + strokes + combined gold curve (dimmed during bypass)
            const float activeAlpha = bypassed ? 0.32f : 1.0f;
            const juce::Colour lowCol = lowShelfColour();
            const juce::Colour highCol = highShelfColour();
            const juce::Colour goldCol = sumGoldColour();

            const float yZeroPx = vt.py (kPlotZeroY);
            {
                const bool lowCut = cachedParams[dsp::mrToneEq::lowGainIndex] < 0.0f;
                const float fillTop = lowCut ? yZeroPx : yTopPx;
                const float fillBot = lowCut ? yBotPx : yZeroPx;
                juce::ColourGradient grad (lowCol.withAlpha ((lowCut ? 0.09f : 0.47f) * activeAlpha), xLeftPx, fillTop,
                                           lowCol.withAlpha ((lowCut ? 0.47f : 0.09f) * activeAlpha), xLeftPx, fillBot, false);
                g.setGradientFill (grad);
                g.fillPath (cachedLowFill);
                g.setColour (lowCol.withAlpha (activeAlpha));
                g.strokePath (cachedLowStroke, juce::PathStrokeType (std::max (1.2f, 1.65f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            {
                const bool highCut = cachedParams[dsp::mrToneEq::highGainIndex] < 0.0f;
                const float fillTop = highCut ? yZeroPx : yTopPx;
                const float fillBot = highCut ? yBotPx : yZeroPx;
                juce::ColourGradient grad (highCol.withAlpha ((highCut ? 0.09f : 0.47f) * activeAlpha), xLeftPx, fillTop,
                                           highCol.withAlpha ((highCut ? 0.47f : 0.09f) * activeAlpha), xLeftPx, fillBot, false);
                g.setGradientFill (grad);
                g.fillPath (cachedHighFill);
                g.setColour (highCol.withAlpha (activeAlpha));
                g.strokePath (cachedHighStroke, juce::PathStrokeType (std::max (1.2f, 1.65f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Compare B/A dashed blue curve drawn above shelf baselines so flat Bank B stays clearly visible
            if (compareOtherBank && ! cachedCompareStroke.isEmpty())
            {
                g.setColour (compareBlueColour());
                const float dashes[2] { 6.0f * s, 5.0f * s };
                juce::Path dashed;
                juce::PathStrokeType (std::max (1.4f, 2.0f * s)).createDashedStroke (dashed, cachedCompareStroke, dashes, 2);
                g.fillPath (dashed);
            }

            // Gold combined response halo + continuous stroke
            g.setColour (colour::canvas.interpolatedWith (goldCol, 0.34f).withAlpha (0.55f * activeAlpha));
            g.strokePath (cachedSumStroke, juce::PathStrokeType (std::max (2.6f, 4.0f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (goldCol.withAlpha (activeAlpha));
            g.strokePath (cachedSumStroke, juce::PathStrokeType (std::max (1.5f, 2.05f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Shelf handle callout tags + dashed connector stems (handles themselves paint as child components on top)
        for (int k = 0; k < 2; ++k)
        {
            const auto pos = shelfHandleLogicalPos (k, cachedParams, plotRangeDb);
            const float nx = pos.x;
            const float ny = std::clamp (pos.y, kPlotTop, kPlotBottom);
            const juce::Colour col = bypassed ? colour::textDim : (k == 0 ? lowShelfColour() : highShelfColour());
            const int freqIdx = k == 0 ? dsp::mrToneEq::lowFreqIndex : dsp::mrToneEq::highFreqIndex;
            const int gainIdx = k == 0 ? dsp::mrToneEq::lowGainIndex : dsp::mrToneEq::highGainIndex;
            const bool topSide = (ny > 174.0f && ny <= kPlotZeroY) || ny >= 261.0f;
            constexpr float tagW = 132.0f;
            constexpr float tagH = 24.0f;
            const float bx = std::clamp (nx - tagW * 0.5f, 60.0f, 854.0f - tagW);
            const float by = std::clamp (ny + (topSide ? -52.0f : 27.0f), 126.0f, 282.0f);

            // Dashed vertical stem from handle to tag edge
            juce::Path stem;
            stem.startNewSubPath (vt.px (nx), vt.py (ny));
            stem.lineTo (vt.px (nx), vt.py (topSide ? (by + tagH) : by));
            const float dashes[2] { 2.0f * s, 3.0f * s };
            juce::Path dashedStem;
            juce::PathStrokeType (std::max (0.9f, 1.1f * s)).createDashedStroke (dashedStem, stem, dashes, 2);
            g.setColour (col);
            g.fillPath (dashedStem);

            const auto box = vt.rectF (bx, by, tagW, tagH);
            g.setColour (colour::canvas.interpolatedWith (col, 0.09f));
            g.fillRoundedRectangle (box, 5.0f * s);
            g.setColour (colour::canvas.interpolatedWith (col, 0.61f));
            g.drawRoundedRectangle (box.reduced (0.5f), 5.0f * s, 1.0f);

            const juce::String tagText = formatFrequency (cachedParams[static_cast<size_t> (freqIdx)])
                                       + "  " + formatSignedDb (cachedParams[static_cast<size_t> (gainIdx)]);
            g.setColour (col);
            g.setFont (monoFont (std::clamp (11.5f * s, 8.0f, 22.0f)));
            g.drawText (tagText, box.reduced (4.0f * s, 0.0f), juce::Justification::centred, true);
        }

        // Explicit BYPASSED badge over plot when bypassed
        if (bypassed)
        {
            const auto badge = vt.rectF (395.0f, 191.0f, 122.0f, 33.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (badge, 7.0f * s);
            g.setColour (cardHairlineColour());
            g.drawRoundedRectangle (badge.reduced (0.5f), 7.0f * s, 1.0f);
            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.0f * s, 8.5f, 22.0f), Weight::semibold).withExtraKerningFactor (0.06f));
            g.drawText ("BYPASSED", badge, juce::Justification::centred, false);
        }
    }

    void MrToneEqView::paintMeterBox (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        const auto box = vt.rectF (876.0f, 111.0f, 62.0f, 224.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (box, 6.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (box.reduced (0.5f), 6.0f * s, 1.0f);

        const float yTopPx = vt.py (kPlotTop);
        const float yBotPx = vt.py (kPlotBottom);

        // Scale markings: +6, 0 (gold), -6, -12, -18, -24, -36, -48
        static constexpr std::array<int, 8> kMarks {{ 6, 0, -6, -12, -18, -24, -36, -48 }};
        g.setFont (monoFont (std::clamp (9.8f * s, 7.0f, 18.0f)));
        for (int d : kMarks)
        {
            const float ly = kPlotBottom - static_cast<float> (d + 48) * kPlotHeight / 54.0f;
            const juce::String lbl = (d > 0 ? "+" : "") + juce::String (d);
            g.setColour (d == 0 ? sumGoldColour() : colour::textDim);
            g.drawText (lbl, juce::Rectangle<float> (vt.px (877.0f), vt.py (ly) - 7.0f * s, 25.0f * s, 14.0f * s),
                        juce::Justification::centredRight, false);
        }

        const std::array<float, 2> peaks {{
            (currentSpectrum.valid && (! bypassed || holdActive)) ? currentSpectrum.peakDbL : -140.0f,
            (currentSpectrum.valid && (! bypassed || holdActive)) ? currentSpectrum.peakDbR : -140.0f
        }};

        juce::ColourGradient levelGrad (colour::danger, 0.0f, yTopPx, lowShelfColour(), 0.0f, yBotPx, false);
        levelGrad.addColour (0.17, sumGoldColour());
        levelGrad.addColour (0.50, colour::accent);

        for (int c = 0; c < 2; ++c)
        {
            const float bx = 906.0f + static_cast<float> (c) * 14.0f;
            const auto track = vt.rectF (bx, kPlotTop, 9.0f, kPlotHeight);
            g.setColour (colour::control);
            g.fillRoundedRectangle (track, 2.0f * s);

            const float db = peaks[static_cast<size_t> (c)];
            const float pyLogical = std::clamp (kPlotBottom - (db + 48.0f) * kPlotHeight / 54.0f, kPlotTop, kPlotBottom);
            if (pyLogical < kPlotBottom - 0.5f)
            {
                const auto fill = vt.rectF (bx, pyLogical, 9.0f, kPlotBottom - pyLogical);
                g.setGradientFill (levelGrad);
                g.fillRoundedRectangle (fill, 1.0f * s);
            }

            // 49 crisp LED segment dividers
            g.setColour (colour::canvas);
            for (int j = 1; j < 49; ++j)
            {
                const float sy = vt.py (kPlotTop + static_cast<float> (j) * kPlotHeight / 49.0f);
                g.drawLine (track.getX(), sy, track.getRight(), sy, std::max (0.65f, 0.85f * s));
            }

            // Peak cap marker
            if (db >= -48.0f)
            {
                const float capY = vt.py (pyLogical);
                g.setColour (db > 0.0f ? colour::danger : colour::text);
                g.drawLine (track.getX() - 0.5f, capY, track.getRight() + 0.5f, capY, std::max (1.2f, 1.8f * s));
            }

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.0f * s, 8.0f, 20.0f), Weight::semibold));
            g.drawText (c == 0 ? "L" : "R", vt.rectF (bx - 2.0f, 317.0f, 13.0f, 16.0f), juce::Justification::centred, false);
        }
    }

    void MrToneEqView::paintControlsPanel (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        const auto card = vt.rectF (12.0f, 354.0f, 936.0f, 155.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (card.reduced (0.5f), 10.0f * s, 1.0f);

        // Group vertical dividers
        g.setColour (cardHairlineColour());
        g.drawLine (vt.px (325.0f), vt.py (368.0f), vt.px (325.0f), vt.py (495.0f), 1.0f);
        g.drawLine (vt.px (635.0f), vt.py (368.0f), vt.px (635.0f), vt.py (495.0f), 1.0f);

        // Section headers with flanking colored rules
        const std::array<std::tuple<float, float, const char*, juce::Colour>, 3> groups {{
            { 169.0f, 54.0f, "LOW SHELF",       lowShelfColour() },
            { 480.0f, 75.0f, "TRANSFORMER I/O", sumGoldColour() },
            { 791.0f, 54.0f, "HIGH SHELF",      highShelfColour() }
        }};
        g.setFont (font (std::clamp (11.0f * s, 8.0f, 21.0f), Weight::semibold).withExtraKerningFactor (0.11f));
        for (const auto& [gx, half, title, col] : groups)
        {
            const juce::Colour ruleCol = colour::raised.interpolatedWith (col, 0.38f);
            g.setColour (ruleCol);
            g.drawLine (vt.px (gx - 130.0f), vt.py (373.0f), vt.px (gx - half), vt.py (373.0f), 1.0f);
            g.drawLine (vt.px (gx + half), vt.py (373.0f), vt.px (gx + 130.0f), vt.py (373.0f), 1.0f);
            g.setColour (col);
            g.drawText (title, vt.rectF (gx - half, 364.0f, half * 2.0f, 18.0f), juce::Justification::centred, false);
        }

        // Dial captions above each knob
        g.setColour (colour::text);
        g.setFont (font (std::clamp (12.7f * s, 8.5f, 24.0f), Weight::semibold));
        for (int idx : kVisualOrder)
        {
            const auto ui = static_cast<size_t> (idx);
            const float cx = kDialCenterX[ui];
            g.drawText (kParamUiLabels[ui], vt.rectF (cx - 56.0f, 384.0f, 112.0f, 19.0f), juce::Justification::centred, false);
        }
    }

    void MrToneEqView::paintFooter (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        g.setColour (cardHairlineColour());
        g.drawLine (vt.px (12.0f), vt.py (519.0f), vt.px (948.0f), vt.py (519.0f), 1.0f);
        g.drawLine (vt.px (309.0f), vt.py (531.0f), vt.px (309.0f), vt.py (551.0f), 1.0f);

        // Output Peak pill (656, 527, 144, 28)
        const auto peakPill = vt.rectF (656.0f, 527.0f, 144.0f, 28.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (peakPill, 5.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (peakPill.reduced (0.5f), 5.0f * s, 1.0f);

        const float maxPeakDb = (currentSpectrum.valid && (! bypassed || holdActive))
            ? std::max (currentSpectrum.peakDbL, currentSpectrum.peakDbR)
            : -140.0f;
        const juce::String peakText = bypassed ? "Bypassed" : ("Peak  " + formatPeakDb (maxPeakDb));
        const juce::Colour peakCol = bypassed ? colour::textDim
                                   : (maxPeakDb > 0.0f ? colour::danger : lowShelfColour());
        g.setColour (peakCol);
        g.setFont (font (std::clamp (12.0f * s, 8.5f, 23.0f), Weight::semibold));
        g.drawText (peakText, peakPill.reduced (4.0f, 0.0f), juce::Justification::centred, true);
    }

    void MrToneEqView::paint (juce::Graphics& g)
    {
        const auto vt = computeTransform();
        const float s = vt.s;

        g.fillAll (colour::canvas);

        // Outer chassis shell (1, 1, 958, 558, rx=14)
        const auto shell = vt.rectF (1.0f, 1.0f, 958.0f, 558.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (shell, 14.0f * s);
        g.setColour (cardStrokeColour());
        g.drawRoundedRectangle (shell.reduced (0.5f), 14.0f * s, 1.2f);

        paintHeader (g, vt);
        paintResponsePanel (g, vt);
        paintMeterBox (g, vt);
        paintControlsPanel (g, vt);
        paintFooter (g, vt);
    }

    void MrToneEqView::paintOverChildren (juce::Graphics& g)
    {
        if (! hoverVisible || dragShelf >= 0 || activeOverlay != OverlayKind::none)
            return;
        const auto vt = computeTransform();
        const float s = vt.s;
        const juce::String text = hoverProbeText();
        if (text.isEmpty())
            return;

        const auto f = monoFont (std::clamp (11.5f * s, 8.5f, 21.0f));
        const float tw = juce::GlyphArrangement::getStringWidth (f, text) + 18.0f * s;
        const float th = 22.0f * s;
        const float cx = std::clamp (vt.px (hoverLogicalPt.x), vt.px (kPlotLeft) + tw * 0.5f + 4.0f, vt.px (kPlotRight) - tw * 0.5f - 4.0f);
        const float ly = hoverLogicalPt.y > 175.0f ? (hoverLogicalPt.y - 34.0f) : (hoverLogicalPt.y + 14.0f);
        const auto box = juce::Rectangle<float> (cx - tw * 0.5f, vt.py (ly), tw, th);

        g.setColour (colour::raised);
        g.fillRoundedRectangle (box, 6.0f * s);
        g.setColour (cardStrokeColour());
        g.drawRoundedRectangle (box.reduced (0.5f), 6.0f * s, 1.0f);
        g.setColour (colour::text);
        g.setFont (f);
        g.drawText (text, box, juce::Justification::centred, false);
    }
}
