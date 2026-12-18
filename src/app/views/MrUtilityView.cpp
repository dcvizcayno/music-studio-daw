#include "MrUtilityView.h"

#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr double kPi    = 3.14159265358979323846;
        constexpr double kTwoPi = 6.28318530717958647692;
        constexpr float kStartAngle = -2.4260077f;  // -139 deg
        constexpr float kEndAngle   =  2.4260077f;  // +139 deg

        constexpr std::array<int, 5> kDialParamIndices {
            dsp::mrUtility::gainDbIndex,
            dsp::mrUtility::widthIndex,
            dsp::mrUtility::balanceIndex,
            dsp::mrUtility::amountIndex,
            dsp::mrUtility::delayMsIndex
        };

        constexpr std::array<const char*, 5> kDialLabels {
            "Trim", "Width", "Balance", "Amount", "Delay"
        };

        constexpr std::array<float, 5> kDialCenterX { 85.0f, 225.0f, 365.0f, 501.0f, 595.0f };
        constexpr std::array<float, 5> kDialRadius  { 32.0f,  32.0f,  32.0f,  26.0f,  26.0f };
        constexpr std::array<float, 5> kDialReadW   { 104.0f, 104.0f, 104.0f, 78.0f,  78.0f };

        constexpr std::array<const char*, 4> kBandNames { "Bass", "Low mid", "High mid", "Air" };
        constexpr std::array<const char*, 3> kScopeNames { "Polar Sample", "Polar Level", "Lissajous" };
        constexpr std::array<const char*, 4> kPhaseNames { "Invert L", "Invert R", "Mono", "Swap L/R" };

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::String utf8NegInfDb()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92\xE2\x88\x9E dB");
        }

        [[nodiscard]] juce::Colour plotSurface() noexcept
        {
            return colour::canvas;
        }

        [[nodiscard]] juce::Colour cardHairline() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour strokeLine() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.27f);
        }

        [[nodiscard]] juce::Colour plotGuide() noexcept
        {
            return colour::canvas.interpolatedWith (colour::text, 0.205f);
        }

        [[nodiscard]] juce::Colour plotFaint() noexcept
        {
            return colour::canvas.interpolatedWith (colour::text, 0.10f);
        }

        [[nodiscard]] juce::String formatHzCompact (double hz)
        {
            if (hz >= 1000.0)
            {
                const double k = std::round ((hz / 1000.0) * 100.0) / 100.0;
                juce::String s (k, 2);
                while (s.containsChar ('.') && (s.endsWithChar ('0') || s.endsWithChar ('.')))
                    s = s.dropLastCharacters (1);
                return s + "k Hz";
            }
            return juce::String (juce::roundToInt (hz)) + " Hz";
        }

        [[nodiscard]] juce::String formatPercentClean (double frac)
        {
            const double pct = std::round (frac * 10000.0) / 100.0;
            if (std::abs (pct - std::round (pct)) < 0.05)
                return juce::String (juce::roundToInt (pct)) + "%";
            return juce::String (pct, 1) + "%";
        }

        [[nodiscard]] bool parseNumericToken (const juce::String& raw, double& outVal, bool& hadKilo)
        {
            hadKilo = false;
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            if (s.contains ("khz") || (s.containsChar ('k') && ! s.contains ("ok")))
                hadKilo = true;
            s = s.replace ("khz", "").replace ("hz", "").replace ("db", "")
                 .replace ("ms", "").replace ("%", "").replace ("k", "")
                 .replace ("+", "").trim();
            if (s.isEmpty())
                return false;
            char* endPtr = nullptr;
            const std::string utf = s.toStdString();
            const double v = std::strtod (utf.c_str(), &endPtr);
            if (endPtr == utf.c_str() || ! std::isfinite (v))
                return false;
            while (*endPtr == ' ' || *endPtr == '\t')
                ++endPtr;
            if (*endPtr != '\0')
                return false;
            outVal = v;
            return true;
        }

        [[nodiscard]] float measureWrappedHeight (const juce::String& text, const juce::Font& f, float width)
        {
            juce::AttributedString as;
            as.setWordWrap (juce::AttributedString::byWord);
            as.setLineSpacing (2.0f);
            as.append (text, f, colour::text);
            juce::TextLayout tl;
            tl.createLayout (as, std::max (40.0f, width));
            return tl.getHeight();
        }

        void drawWrappedText (juce::Graphics& g, const juce::String& text, const juce::Font& f,
                              juce::Colour col, juce::Rectangle<float> area)
        {
            juce::AttributedString as;
            as.setWordWrap (juce::AttributedString::byWord);
            as.setLineSpacing (2.0f);
            as.append (text, f, col);
            juce::TextLayout tl;
            tl.createLayout (as, std::max (40.0f, area.getWidth()));
            tl.draw (g, area);
        }

        void paintPanelCard (juce::Graphics& g, juce::Rectangle<float> r, float s)
        {
            const float rad = std::clamp (10.0f * s, 5.0f, 15.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (r, rad);
            g.setColour (cardHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);
        }
    }

    // =========================================================================
    // Pure Analyzer, Piecewise-Log Layout & Formatting Helpers
    // =========================================================================
    float MrUtilityView::freqToLogicalY (float freqHz) noexcept
    {
        const double f = std::clamp (static_cast<double> (freqHz), 20.0, 20000.0);
        return static_cast<float> (320.0 - 202.0 * std::log10 (f / 20.0) / 3.0);
    }

    std::array<float, 5> MrUtilityView::computeBandEdges (float split1Hz, float split2Hz, float split3Hz) noexcept
    {
        // Guarantees at least 40 logical px vertical room per band across 118..320 (202 px total).
        std::array<float, 5> e {};
        e[0] = 320.0f;
        const std::array<float, 3> splits { split1Hz, split2Hz, split3Hz };
        for (int k = 1; k < 4; ++k)
        {
            const float rawY = freqToLogicalY (splits[static_cast<size_t> (k - 1)]);
            const float minY = 118.0f + static_cast<float> (4 - k) * 40.0f;
            const float maxY = e[static_cast<size_t> (k - 1)] - 40.0f;
            e[static_cast<size_t> (k)] = std::clamp (rawY, minY, maxY);
        }
        e[4] = 118.0f;
        return e;
    }

    float MrUtilityView::mapSpectrumIndexToLogicalY (int idx, float split1Hz, float split2Hz, float split3Hz,
                                                     const std::array<float, 5>& edges) noexcept
    {
        const float y = 320.0f - 202.0f * (static_cast<float> (idx) / static_cast<float> (spectrumPoints - 1));
        const std::array<float, 5> h {
            320.0f, freqToLogicalY (split1Hz), freqToLogicalY (split2Hz), freqToLogicalY (split3Hz), 118.0f
        };
        int k = 0;
        while (k < 3 && y < h[static_cast<size_t> (k + 1)])
            ++k;
        const float denom = h[static_cast<size_t> (k + 1)] - h[static_cast<size_t> (k)];
        if (std::abs (denom) < 1.0e-5f)
            return edges[static_cast<size_t> (k)];
        const float t = (y - h[static_cast<size_t> (k)]) / denom;
        return edges[static_cast<size_t> (k)] + t * (edges[static_cast<size_t> (k + 1)] - edges[static_cast<size_t> (k)]);
    }

    std::array<float, MrUtilityView::spectrumPoints> MrUtilityView::computeHannSpectrum (
        const float* samples, int numSamples, double sampleRate) noexcept
    {
        std::array<float, spectrumPoints> out {};
        if (samples == nullptr || numSamples <= 0)
            return out;

        constexpr int N = dsp::mrUtility::analyzerFftSize; // 4096
        std::vector<float> re (static_cast<size_t> (N), 0.0f);
        std::vector<float> im (static_cast<size_t> (N), 0.0f);

        const int copyCount = std::min (N, numSamples);
        const int srcStart = numSamples - copyCount;
        const int dstStart = N - copyCount;
        for (int i = 0; i < copyCount; ++i)
        {
            const int idx = dstStart + i;
            const float win = static_cast<float> (0.5 - 0.5 * std::cos (kTwoPi * static_cast<double> (idx) / static_cast<double> (N)));
            const float v = samples[srcStart + i];
            re[static_cast<size_t> (idx)] = std::isfinite (v) ? (v * win) : 0.0f;
        }

        // Iterative radix-2 Cooley-Tukey FFT (off audio thread)
        for (int i = 1, j = 0; i < N; ++i)
        {
            int bit = N >> 1;
            for (; (j & bit) != 0; bit >>= 1)
                j ^= bit;
            j ^= bit;
            if (i < j)
                std::swap (re[static_cast<size_t> (i)], re[static_cast<size_t> (j)]);
        }

        for (int len = 2; len <= N; len <<= 1)
        {
            const int half = len >> 1;
            const double ang = -kTwoPi / static_cast<double> (len);
            const float wStepRe = static_cast<float> (std::cos (ang));
            const float wStepIm = static_cast<float> (std::sin (ang));
            for (int start = 0; start < N; start += len)
            {
                float wRe = 1.0f;
                float wIm = 0.0f;
                for (int j = 0; j < half; ++j)
                {
                    const size_t i0 = static_cast<size_t> (start + j);
                    const size_t i1 = static_cast<size_t> (start + j + half);
                    const float pRe = re[i1] * wRe - im[i1] * wIm;
                    const float pIm = re[i1] * wIm + im[i1] * wRe;
                    re[i1] = re[i0] - pRe;
                    im[i1] = im[i0] - pIm;
                    re[i0] += pRe;
                    im[i0] += pIm;
                    const float nextRe = wRe * wStepRe - wIm * wStepIm;
                    wIm = wRe * wStepIm + wIm * wStepRe;
                    wRe = nextRe;
                }
            }
        }

        constexpr int halfBins = N / 2;
        std::vector<float> mag (static_cast<size_t> (halfBins), 0.0f);
        const float norm = 4.0f / static_cast<float> (N);
        for (int k = 0; k < halfBins; ++k)
            mag[static_cast<size_t> (k)] = std::hypot (re[static_cast<size_t> (k)], im[static_cast<size_t> (k)]) * norm;

        const double sr = (std::isfinite (sampleRate) && sampleRate > 8000.0) ? sampleRate : 48000.0;
        const double maxFreq = std::min (20000.0, sr * 0.49);
        const double ratio = std::max (1.01, maxFreq / 20.0);

        for (int k = 0; k < spectrumPoints; ++k)
        {
            const double freq = 20.0 * std::pow (ratio, static_cast<double> (k) / static_cast<double> (spectrumPoints - 1));
            const double binF = std::clamp (freq * static_cast<double> (N) / sr, 0.0, static_cast<double> (halfBins - 2));
            const int b = static_cast<int> (std::floor (binF));
            const float frac = static_cast<float> (binF - static_cast<double> (b));
            float m = mag[static_cast<size_t> (b)] + (mag[static_cast<size_t> (b + 1)] - mag[static_cast<size_t> (b)]) * frac;

            const int lo = std::clamp (static_cast<int> (std::ceil (binF * 0.97)), 0, halfBins - 1);
            const int hi = std::clamp (static_cast<int> (std::floor (binF * 1.03)), 0, halfBins - 1);
            for (int j = lo; j <= hi; ++j)
                if (mag[static_cast<size_t> (j)] > m)
                    m = mag[static_cast<size_t> (j)];

            const double db = 20.0 * std::log10 (std::max (1.0e-7, static_cast<double> (m)));
            out[static_cast<size_t> (k)] = static_cast<float> (std::clamp ((db + 88.0) / 82.0, 0.0, 1.0));
        }
        return out;
    }

    juce::String MrUtilityView::formatParamValue (int paramIndex, double value)
    {
        const auto& specs = dsp::mrUtility::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return juce::String (value, 2);

        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        if (sp.toggle)
            return value >= 0.5 ? "On" : "Off";

        switch (paramIndex)
        {
            case dsp::mrUtility::gainDbIndex:
            {
                const double c = std::clamp (value, -36.0, 36.0);
                if (std::abs (c) < 0.05)
                    return "0.0 dB";
                return (c > 0.0 ? "+" : "") + juce::String (c, 1) + " dB";
            }
            case dsp::mrUtility::balanceIndex:
            {
                const double pct = std::round (std::clamp (value, -1.0, 1.0) * 1000.0) / 10.0;
                if (std::abs (pct) < 0.05)
                    return "C";
                const bool whole = std::abs (pct - std::round (pct)) < 0.05;
                return (pct < 0.0 ? "L " : "R ") + juce::String (std::abs (pct), whole ? 0 : 1) + "%";
            }
            case dsp::mrUtility::widthIndex:
            case dsp::mrUtility::band1WidthIndex:
            case dsp::mrUtility::band2WidthIndex:
            case dsp::mrUtility::band3WidthIndex:
            case dsp::mrUtility::band4WidthIndex:
                return formatPercentClean (std::clamp (value, 0.0, 2.0));
            case dsp::mrUtility::amountIndex:
                return formatPercentClean (std::clamp (value, 0.0, 1.0));
            case dsp::mrUtility::delayMsIndex:
            {
                const double ms = std::clamp (value, 1.0, 30.0);
                const bool whole = std::abs (ms - std::round (ms)) < 0.05;
                return juce::String (ms, whole ? 0 : 1) + " ms";
            }
            case dsp::mrUtility::split1Index:
            case dsp::mrUtility::split2Index:
            case dsp::mrUtility::split3Index:
                return formatHzCompact (std::clamp (value, static_cast<double> (sp.min), static_cast<double> (sp.max)));
            default:
                return juce::String (value, 2);
        }
    }

    juce::String MrUtilityView::formatPeakDb (float peakLinear)
    {
        if (! std::isfinite (peakLinear) || peakLinear <= 1.0e-5f)
            return utf8NegInfDb();
        const double db = 20.0 * std::log10 (static_cast<double> (peakLinear));
        if (db <= -100.0)
            return utf8NegInfDb();
        if (std::abs (db) < 0.05)
            return "0.0 dB";
        return (db > 0.0 ? "+" : "") + juce::String (db, 1) + " dB";
    }

    juce::String MrUtilityView::formatCorrelation (float corr, bool signalPresent)
    {
        if (! signalPresent || ! std::isfinite (corr))
            return "--";
        const float c = std::clamp (corr, -1.0f, 1.0f);
        if (c > 0.005f)
            return "+" + juce::String (c, 2);
        return juce::String (c, 2);
    }

    // =========================================================================
    // Default Scale Persistence
    // =========================================================================
    float MrUtilityView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrUtilityDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrUtilityView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrUtilityDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrUtilityView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrUtilityDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================
    // Local v5.1 Layered Rotary Dial LookAndFeel (zero hardcoded colours)
    // =========================================================================
    struct MrUtilityView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrUtilityView& o) : owner (o) {}

        struct CachedDial
        {
            juce::Image img;
            int w = 0, h = 0;
            int posQ = -1;
            bool enabled = true;
            bool focused = false;
            bool compact = false;
            juce::String lookId;
            juce::uint32 accentArgb = 0;
        };

        std::array<CachedDial, 5> cache {};

        void invalidateAll()
        {
            for (auto& c : cache)
                c.img = {};
        }

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            if (w <= 0 || h <= 0)
                return;
            const int slot = std::clamp (static_cast<int> (s.getProperties().getWithDefault ("utilSlot", 0)), 0, 4);
            const int paramIdx = kDialParamIndices[static_cast<size_t> (slot)];
            const bool dialEnabled = static_cast<bool> (s.getProperties().getWithDefault ("utilEnabled", true));
            const bool focused = s.hasKeyboardFocus (false);
            const bool compact = owner.currentScale() < 0.70f;
            const int posQ = juce::roundToInt (pos * 2048.0f);
            const auto& lk = currentLook();
            const auto col = dialEnabled ? owner.semanticColourForParam (paramIdx)
                                         : colour::raised.interpolatedWith (colour::text, 0.42f);

            auto& entry = cache[static_cast<size_t> (slot)];
            const bool valid = entry.img.isValid()
                            && entry.w == w && entry.h == h
                            && entry.posQ == posQ
                            && entry.enabled == dialEnabled
                            && entry.focused == focused
                            && entry.compact == compact
                            && entry.lookId == lk.id
                            && entry.accentArgb == col.getARGB();

            if (! valid)
            {
                entry.img = juce::Image (juce::Image::ARGB, w, h, true);
                juce::Graphics ig (entry.img);
                renderDialUncached (ig, w, h, pos, startAngle, endAngle, paramIdx, dialEnabled, focused, compact, col);
                entry.w = w;
                entry.h = h;
                entry.posQ = posQ;
                entry.enabled = dialEnabled;
                entry.focused = focused;
                entry.compact = compact;
                entry.lookId = lk.id;
                entry.accentArgb = col.getARGB();
            }
            g.drawImageAt (entry.img, x, y);
        }

        void renderDialUncached (juce::Graphics& g, int w, int h, float pos,
                                 float startAngle, float endAngle, int paramIdx,
                                 bool enabled, bool focused, bool compact, juce::Colour col)
        {
            const auto bounds = juce::Rectangle<int> (0, 0, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const float logicalR = (paramIdx == dsp::mrUtility::amountIndex || paramIdx == dsp::mrUtility::delayMsIndex) ? 26.0f : 32.0f;
            const float arcR = side * (logicalR / (2.0f * (logicalR + 10.0f)));
            const float sc = arcR / logicalR;
            const auto centre = bounds.getCentre();

            const bool bipolar = (paramIdx == dsp::mrUtility::gainDbIndex || paramIdx == dsp::mrUtility::balanceIndex);
            const bool centerDetent = bipolar || (paramIdx == dsp::mrUtility::widthIndex);
            const float angle = startAngle + pos * (endAngle - startAngle);
            const float zeroAngle = bipolar ? (0.5f * (startAngle + endAngle)) : startAngle;

            const auto& lk = currentLook();
            const juce::Colour dialCol = colour::controlHover;
            const juce::Colour shade = colour::canvas;
            const juce::Colour ringBg = colour::raised.interpolatedWith (colour::text, 0.24f);
            const juce::Colour minorTick = colour::raised.interpolatedWith (colour::text, 0.34f);

            // 1. Perimeter radial ticks (32 intervals at normal scale, 8 when compact)
            const int tickCount = compact ? 8 : 32;
            for (int k = 0; k <= tickCount; ++k)
            {
                const bool major = compact || (k % 4 == 0);
                const float frac = static_cast<float> (k) / static_cast<float> (tickCount);
                const float ta = startAngle + frac * (endAngle - startAngle);
                const float rIn = arcR + 3.5f * sc;
                const float rOut = arcR + (major ? 6.8f : 4.8f) * sc;
                g.setColour (major ? colour::textDim : minorTick);
                g.drawLine ({ centre.getPointOnCircumference (rIn, ta),
                              centre.getPointOnCircumference (rOut, ta) },
                            std::max (0.65f, (major ? 1.2f : 0.8f) * sc));
            }

            // 2. 278-degree track arc + value arc + center tick mark
            {
                juce::Path track;
                track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
                g.setColour (ringBg);
                g.strokePath (track, juce::PathStrokeType (std::max (1.6f, 2.9f * sc),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }
            if (std::abs (angle - zeroAngle) > 0.01f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f,
                                      std::min (zeroAngle, angle), std::max (zeroAngle, angle), true);
                g.setColour (col);
                g.strokePath (valArc, juce::PathStrokeType (std::max (1.7f, 3.0f * sc),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
            }
            if (centerDetent)
            {
                const float midA = 0.5f * (startAngle + endAngle);
                g.setColour (col);
                g.drawLine ({ centre.getPointOnCircumference (arcR + 3.4f * sc, midA),
                              centre.getPointOnCircumference (arcR + 7.0f * sc, midA) },
                            std::max (1.0f, 1.75f * sc));
            }

            // 3. Cast shadow, alloy bevel, and radial dome face
            {
                const float shR = arcR * 0.98f;
                const auto shC = centre.translated (0.0f, 2.5f * sc);
                juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.90f : 0.25f), shC.x, shC.y,
                                             shade.withAlpha (0.0f), shC.x + shR, shC.y, true);
                shGrad.addColour (0.50, shade.withAlpha (lk.dark ? 0.62f : 0.14f));
                g.setGradientFill (shGrad);
                g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shC));

                const float outerR = arcR * 0.90f;
                g.setColour (shade);
                g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                const float alloyR = arcR * 0.86f;
                juce::ColourGradient alloyGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.50f : 0.20f),
                                                centre.x, centre.y - alloyR,
                                                dialCol.interpolatedWith (colour::text, 0.26f),
                                                centre.x, centre.y + alloyR, false);
                alloyGrad.addColour (0.33, dialCol.interpolatedWith (colour::text, 0.16f));
                alloyGrad.addColour (0.67, shade);
                g.setGradientFill (alloyGrad);
                g.fillEllipse (juce::Rectangle<float> (alloyR * 2.0f, alloyR * 2.0f).withCentre (centre));

                const float midR = arcR * 0.80f;
                g.setColour (dialCol);
                g.fillEllipse (juce::Rectangle<float> (midR * 2.0f, midR * 2.0f).withCentre (centre));

                const float faceR = arcR * 0.75f;
                juce::ColourGradient faceGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.15f : 0.45f),
                                               centre.x - faceR * 0.08f, centre.y - faceR * 0.44f,
                                               dialCol.interpolatedWith (shade, lk.dark ? 0.45f : 0.16f),
                                               centre.x + faceR * 0.60f, centre.y + faceR * 0.68f, true);
                faceGrad.addColour (0.50, dialCol);
                g.setGradientFill (faceGrad);
                g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                g.setColour (shade.withAlpha (lk.dark ? 0.90f : 0.35f));
                g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 0.7f * sc));

                const float rimR = arcR * 0.70f;
                g.setColour (dialCol.interpolatedWith (colour::text, 0.14f));
                g.drawEllipse (juce::Rectangle<float> (rimR * 2.0f, rimR * 2.0f).withCentre (centre), std::max (0.5f, 0.7f * sc));

                if (! compact && side >= 54.0f)
                {
                    g.setColour (dialCol.interpolatedWith (colour::text, 0.13f).withAlpha (0.35f));
                    for (int j = 0; j < 4; ++j)
                    {
                        const float rr = arcR * (0.25f + static_cast<float> (j) * 0.088f);
                        g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), std::max (0.3f, 0.25f * sc));
                    }
                }
            }

            // 4. High-contrast pointer line + endpoint dot
            {
                const auto p0 = centre.getPointOnCircumference (arcR * 0.23f, angle);
                const auto p1 = centre.getPointOnCircumference (arcR * 0.66f, angle);
                g.setColour (shade.withAlpha (0.90f));
                g.drawLine ({ p0, p1 }, std::max (1.8f, 3.3f * sc));
                g.setColour (enabled ? colour::text : colour::textDim);
                g.drawLine ({ p0, p1 }, std::max (1.2f, 2.3f * sc));

                const auto dotPt = centre.getPointOnCircumference (arcR, angle);
                const float dotR = std::max (1.7f, 2.45f * sc);
                g.setColour (col);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                g.setColour (plotSurface());
                g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.6f, 0.95f * sc));
            }

            // 5. Keyboard focus ring
            if (focused)
            {
                const float fR = arcR + 8.5f * sc;
                g.setColour (colour::accent);
                g.drawEllipse (juce::Rectangle<float> (fR * 2.0f, fR * 2.0f).withCentre (centre), std::max (1.4f, 1.8f * sc));
            }
        }

        MrUtilityView& owner;
    };

    // =========================================================================
    // Clickable Value Readout Pill (inline numeric editing + keyboard stepping)
    // =========================================================================
    struct MrUtilityView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrUtilityView& o, int idx) : owner (o), paramIndex (idx)
        {
            const auto& sp = dsp::mrUtility::specs()[static_cast<size_t> (idx)];
            setWantsKeyboardFocus (true);
            setTitle (juce::String (sp.name) + " value");
            setTooltip (juce::String (sp.name) + " - click or press Enter to type a value (Escape cancels)");
            setMouseCursor (juce::MouseCursor::IBeamCursor);
        }

        void setDisplay (const juce::String& t, bool isActive)
        {
            if (text != t || enabledState != isActive)
            {
                text = t;
                enabledState = isActive;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = std::clamp (4.5f * s, 2.5f, 8.0f);

            g.setColour (plotSurface());
            g.fillRoundedRectangle (r, rad);
            const bool focused = hasKeyboardFocus (true) || (inlineEditor != nullptr && inlineEditor->isVisible());
            g.setColour (focused ? colour::accent : (hovered ? strokeLine() : cardHairline()));
            g.drawRoundedRectangle (r.reduced (0.5f), rad, focused ? 1.5f : 1.0f);

            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const auto ink = enabledState
                ? owner.readableAccent (owner.semanticColourForParam (paramIndex))
                : colour::text.interpolatedWith (colour::textDim, 0.65f);
            g.setColour (ink);
            g.setFont (monoFont (std::clamp (12.4f * s, 8.0f, 22.0f)));
            g.drawFittedText (text, getLocalBounds().reduced (std::max (2, juce::roundToInt (4.0f * s)), 0),
                              juce::Justification::centred, 1, 0.72f);
        }

        void resized() override
        {
            if (inlineEditor != nullptr)
                inlineEditor->setBounds (getLocalBounds().reduced (2, 1));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent&) override
        {
            grabKeyboardFocus();
            activateEditor();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                activateEditor();
                return true;
            }
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (paramIndex, +1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (paramIndex, -1, k.getModifiers().isShiftDown());
                return true;
            }
            return false;
        }

        void activateEditor()
        {
            if (inlineEditor == nullptr)
            {
                inlineEditor = std::make_unique<juce::TextEditor>();
                inlineEditor->setMultiLine (false);
                inlineEditor->setReturnKeyStartsNewLine (false);
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setBorder (juce::BorderSize<int> (0));
                inlineEditor->onReturnKey = [this]
                {
                    const auto entered = inlineEditor->getText();
                    dismissEditor();
                    (void) owner.commitValueText (paramIndex, entered);
                };
                inlineEditor->onEscapeKey = [this] { dismissEditor(); };
                inlineEditor->onFocusLost = [this]
                {
                    if (inlineEditor != nullptr && inlineEditor->isVisible())
                    {
                        const auto entered = inlineEditor->getText();
                        dismissEditor();
                        (void) owner.commitValueText (paramIndex, entered);
                    }
                };
                addChildComponent (*inlineEditor);
            }

            const float s = owner.currentScale();
            inlineEditor->setFont (monoFont (std::clamp (12.0f * s, 8.0f, 20.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, plotSurface());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

            const double cur = static_cast<double> (owner.paramValue (paramIndex));
            juce::String initial;
            if (paramIndex == dsp::mrUtility::balanceIndex)
                initial = juce::String (std::round (cur * 1000.0) / 10.0, 1);
            else if (paramIndex == dsp::mrUtility::widthIndex || paramIndex == dsp::mrUtility::amountIndex)
                initial = juce::String (juce::roundToInt (cur * 100.0));
            else
                initial = juce::String (cur, 1);

            inlineEditor->setText (initial, false);
            inlineEditor->setVisible (true);
            inlineEditor->grabKeyboardFocus();
            inlineEditor->selectAll();
            repaint();
        }

        void dismissEditor()
        {
            if (inlineEditor != nullptr)
                inlineEditor->setVisible (false);
            repaint();
        }

        MrUtilityView& owner;
        int paramIndex = 0;
        bool hovered = false;
        bool enabledState = true;
        juce::String text;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================
    // Vectorscope Mode & Hold Buttons
    // =========================================================================
    struct MrUtilityView::ModeButton final : public juce::Button
    {
        ModeButton (MrUtilityView& o, const juce::String& label)
            : juce::Button (label), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (label);
        }

        void setActive (bool on)
        {
            if (active != on)
            {
                active = on;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            const auto bg = active ? colour::accent
                                   : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (active ? colour::accent : cardHairline()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            g.setColour (active ? colour::onAccent : colour::text);
            g.setFont (font (std::clamp (11.7f * s, 7.5f, 20.0f), Weight::semibold));
            g.drawFittedText (getButtonText(), getLocalBounds().reduced (3, 0), juce::Justification::centred, 1, 0.72f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrUtilityView& owner;
        bool active = false;
    };

    // =========================================================================
    // Phase & Channel Toggle Button (with Tabler check icon when active)
    // =========================================================================
    struct MrUtilityView::PillActionButton final : public juce::Button
    {
        PillActionButton (MrUtilityView& o, const juce::String& label)
            : juce::Button (label), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (label);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            const bool on = getToggleState();

            const auto bg = on ? colour::accent
                               : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (on ? colour::accent : cardHairline()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const auto fg = on ? colour::onAccent : colour::text;
            if (on)
            {
                const float icSz = std::clamp (14.5f * s, 9.0f, 22.0f);
                const auto icBox = juce::Rectangle<float> (r.getX() + 9.0f * s, r.getCentreY() - icSz * 0.5f, icSz, icSz);
                tabler::draw (g, tabler::Icon::check, icBox, fg, 2.0f);
            }
            g.setColour (fg);
            g.setFont (font (std::clamp (12.4f * s, 8.0f, 22.0f), Weight::semibold));
            g.drawFittedText (getButtonText(), getLocalBounds().reduced (4, 0), juce::Justification::centred, 1, 0.72f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrUtilityView& owner;
    };

    // =========================================================================
    // Compact v5.1 Pill Switch (35x18 logical px: Band Width & Stereoize)
    // =========================================================================
    struct MrUtilityView::MiniSwitch final : public juce::Button
    {
        MiniSwitch (MrUtilityView& o, const juce::String& name)
            : juce::Button (name), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = r.getHeight() * 0.5f;
            const bool on = getToggleState();
            const auto activeCol = owner.bypassed ? colour::textDim : colour::accent;

            g.setColour (on ? activeCol : (highlighted ? colour::control : plotSurface()));
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : (on ? activeCol : colour::lineStrong));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const float thumbR = r.getHeight() * 0.34f;
            const float cx = on ? (r.getRight() - rad) : (r.getX() + rad);
            const float cy = r.getCentreY();
            g.setColour (on ? colour::onAccent : colour::textDim);
            g.fillEllipse (cx - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrUtilityView& owner;
    };

    // =========================================================================
    // Compact Borderless Footer / Action Button (Init, Save, Delete, Help, Undo, Redo, Reset bands)
    // =========================================================================
    struct MrUtilityView::FooterIconButton final : public juce::Button
    {
        enum class Glyph { none, save, info, undo, redo, restoreRight };

        FooterIconButton (MrUtilityView& o, const juce::String& label, Glyph g, bool mutedStyle = false)
            : juce::Button (label), owner (o), glyph (g), muted (mutedStyle)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (label);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (5.5f * s, 3.0f, 9.0f);

            if ((highlighted || down) && isEnabled())
            {
                g.setColour (down ? colour::controlDown : colour::controlHover.withAlpha (0.65f));
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.5f);
            }

            const auto textCol = ! isEnabled()
                ? colour::raised.interpolatedWith (colour::text, 0.50f)
                : (muted ? colour::textDim : colour::text);
            const auto iconCol = ! isEnabled() ? textCol : colour::textDim;

            const float fontSz = std::clamp (11.9f * s, 7.5f, 20.0f);
            g.setFont (font (fontSz, Weight::semibold));

            if (glyph == Glyph::undo || glyph == Glyph::redo)
            {
                const float icSz = std::clamp (16.0f * s, 10.0f, 24.0f);
                tabler::draw (g, glyph == Glyph::undo ? tabler::Icon::undo : tabler::Icon::redo,
                              r.withSizeKeepingCentre (icSz, icSz), iconCol, 1.75f);
                return;
            }

            if (glyph == Glyph::restoreRight)
            {
                const float icSz = std::clamp (14.5f * s, 9.0f, 22.0f);
                auto inner = r.reduced (4.0f * s, 0.0f);
                const auto icBox = inner.removeFromRight (icSz).withSizeKeepingCentre (icSz, icSz);
                tabler::draw (g, tabler::Icon::restore, icBox, iconCol, 1.8f);
                inner.removeFromRight (4.0f * s);
                g.setColour (textCol);
                g.drawFittedText (getButtonText(), inner.toNearestInt(), juce::Justification::centredRight, 1, 0.72f);
                return;
            }

            auto inner = r.reduced (3.0f * s, 0.0f);
            if (glyph == Glyph::save)
            {
                const float icSz = std::clamp (13.5f * s, 8.5f, 20.0f);
                const auto box = inner.removeFromLeft (icSz).withSizeKeepingCentre (icSz, icSz);
                g.setColour (iconCol);
                const float bx = box.getX(), by = box.getY(), bw = box.getWidth(), bh = box.getHeight();
                juce::Path p;
                p.startNewSubPath (bx + bw * 0.14f, by + bh * 0.12f);
                p.lineTo (bx + bw * 0.70f, by + bh * 0.12f);
                p.lineTo (bx + bw * 0.88f, by + bh * 0.30f);
                p.lineTo (bx + bw * 0.88f, by + bh * 0.88f);
                p.lineTo (bx + bw * 0.14f, by + bh * 0.88f);
                p.closeSubPath();
                p.startNewSubPath (bx + bw * 0.32f, by + bh * 0.12f);
                p.lineTo (bx + bw * 0.32f, by + bh * 0.38f);
                p.lineTo (bx + bw * 0.66f, by + bh * 0.38f);
                p.lineTo (bx + bw * 0.66f, by + bh * 0.12f);
                p.startNewSubPath (bx + bw * 0.28f, by + bh * 0.88f);
                p.lineTo (bx + bw * 0.28f, by + bh * 0.56f);
                p.lineTo (bx + bw * 0.72f, by + bh * 0.56f);
                p.lineTo (bx + bw * 0.72f, by + bh * 0.88f);
                g.strokePath (p, juce::PathStrokeType (std::max (1.0f, 1.35f * s),
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
                inner.removeFromLeft (4.0f * s);
            }
            else if (glyph == Glyph::info)
            {
                const float icSz = std::clamp (14.5f * s, 9.0f, 20.0f);
                const auto box = inner.removeFromLeft (icSz).withSizeKeepingCentre (icSz, icSz);
                g.setColour (iconCol);
                g.drawEllipse (box.reduced (1.0f), std::max (1.0f, 1.35f * s));
                const float cx = box.getCentreX();
                const float cy = box.getCentreY();
                g.fillEllipse (cx - 0.9f * s, cy - icSz * 0.24f, 1.8f * s, 1.8f * s);
                g.drawLine (cx, cy - icSz * 0.03f, cx, cy + icSz * 0.26f, std::max (1.0f, 1.4f * s));
                inner.removeFromLeft (4.0f * s);
            }

            g.setColour (textCol);
            g.drawFittedText (getButtonText(), inner.toNearestInt(),
                              glyph == Glyph::none ? juce::Justification::centred : juce::Justification::centredLeft,
                              1, 0.72f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrUtilityView& owner;
        Glyph glyph = Glyph::none;
        bool muted = false;
    };

    // =========================================================================
    // Vectorscope Display Widget (Polar Sample, Polar Level, Lissajous)
    // =========================================================================
    struct MrUtilityView::VectorscopeWidget final : public juce::Component
    {
        explicit VectorscopeWidget (MrUtilityView& o) : owner (o)
        {
            setInterceptsMouseClicks (false, false);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            if (r.getWidth() < 20.0f || r.getHeight() < 20.0f)
                return;

            // Logical well is (24, 115, 403, 185)
            const float sx = r.getWidth() / 403.0f;
            const float sy = r.getHeight() / 185.0f;
            const float s = std::min (sx, sy);
            const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);

            const auto plotCol = plotSurface();
            const auto guideCol = plotGuide();
            const auto faintCol = plotFaint();
            const auto aqua = colour::band5;
            const auto sky = colour::band4;
            const auto blue = colour::band3;

            g.setColour (plotCol);
            g.fillRoundedRectangle (r, rad);
            g.setColour (cardHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);

            juce::Graphics::ScopedSaveState clipState (g);
            {
                juce::Path clipP;
                clipP.addRoundedRectangle (r.reduced (1.0f), std::max (2.0f, rad - 1.0f));
                g.reduceClipRegion (clipP);
            }

            auto mapX = [&] (float lx) -> float { return r.getX() + (lx - 24.0f) * sx; };
            auto mapY = [&] (float ly) -> float { return r.getY() + (ly - 115.0f) * sy; };

            const auto& frame = owner.holdActive ? owner.heldFrame : owner.liveFrame;
            const float cx = mapX (226.0f);

            if (owner.currentScopeMode != 2)
            {
                // Polar Sample (0) or Polar Level (1)
                const float cy = mapY (279.0f);
                const float radX = 148.0f * sx;
                const float radY = 148.0f * sy;

                // 4 concentric semicircles (-90..+90 deg)
                for (int k = 1; k <= 4; ++k)
                {
                    const float frac = static_cast<float> (k) * 0.25f;
                    juce::Path arc;
                    arc.addCentredArc (cx, cy, radX * frac, radY * frac, 0.0f,
                                       -static_cast<float> (kPi * 0.5), static_cast<float> (kPi * 0.5), true);
                    g.setColour (k == 4 ? guideCol : faintCol);
                    g.strokePath (arc, juce::PathStrokeType (1.0f));
                }

                // 9 radial spokes (-90..+90 every 22.5 deg)
                const float dash[2] { std::max (2.0f, 3.0f * s), std::max (2.5f, 4.0f * s) };
                for (int k = -4; k <= 4; ++k)
                {
                    const float ang = static_cast<float> (k) * static_cast<float> (kPi / 8.0);
                    const float ex = cx + std::sin (ang) * radX;
                    const float ey = cy - std::cos (ang) * radY;
                    if ((std::abs (k) % 2) == 1)
                    {
                        juce::Path line, dashed;
                        line.startNewSubPath (cx, cy);
                        line.lineTo (ex, ey);
                        juce::PathStrokeType (1.0f).createDashedStroke (dashed, line, dash, 2);
                        g.setColour (faintCol);
                        g.fillPath (dashed);
                    }
                    else
                    {
                        g.setColour (guideCol);
                        g.drawLine (cx, cy, ex, ey, 1.0f);
                    }
                }

                // L / M / R / S axis labels
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (11.0f * s, 7.0f, 18.0f), Weight::semibold));
                auto drawAxisLabel = [&] (float lx, float ly, const char* lbl)
                {
                    g.drawText (lbl, juce::Rectangle<float> (mapX (lx) - 14.0f * s, mapY (ly) - 8.0f * s, 28.0f * s, 16.0f * s),
                                juce::Justification::centred, false);
                };
                for (const auto& [deg, lbl] : std::array<std::pair<float, const char*>, 3> {
                         { { -45.0f, "L" }, { 0.0f, "M" }, { 45.0f, "R" } } })
                {
                    const float ang = deg * static_cast<float> (kPi / 180.0);
                    drawAxisLabel (226.0f + std::sin (ang) * 148.0f * 1.055f,
                                   279.0f - std::cos (ang) * 148.0f * 1.055f, lbl);
                }
                drawAxisLabel (226.0f - 164.0f, 279.0f, "S");
                drawAxisLabel (226.0f + 164.0f, 279.0f, "S");

                if (frame.hasSignal)
                {
                    if (owner.currentScopeMode == 1)
                    {
                        // Polar Level: outer peak envelope + inner energy trace
                        auto buildPolarPath = [&] (const std::array<float, polarBins>& vals) -> juce::Path
                        {
                            juce::Path p;
                            p.startNewSubPath (cx, cy);
                            for (int i = 0; i < polarBins; ++i)
                            {
                                const float ang = static_cast<float> (i - 72) * static_cast<float> (kPi / 144.0);
                                const float u = vals[static_cast<size_t> (i)] * 0.965f;
                                p.lineTo (cx + std::sin (ang) * radX * u, cy - std::cos (ang) * radY * u);
                            }
                            p.closeSubPath();
                            return p;
                        };

                        const auto outerPath = buildPolarPath (frame.polarLevels);
                        juce::ColourGradient grad (aqua.withAlpha (0.80f), cx, cy - radY,
                                                   blue.withAlpha (0.23f), cx, cy, false);
                        grad.addColour (0.50, sky.withAlpha (0.54f));
                        g.setGradientFill (grad);
                        g.fillPath (outerPath);
                        g.setColour (aqua);
                        g.strokePath (outerPath, juce::PathStrokeType (std::max (1.0f, 1.45f * s),
                                                                       juce::PathStrokeType::curved,
                                                                       juce::PathStrokeType::rounded));

                        const auto innerPath = buildPolarPath (frame.polarEnergy);
                        g.setColour (plotCol.interpolatedWith (sky, 0.36f).withAlpha (0.74f));
                        g.fillPath (innerPath);
                        g.setColour (sky.withAlpha (0.78f));
                        g.strokePath (innerPath, juce::PathStrokeType (std::max (1.0f, 1.45f * s),
                                                                       juce::PathStrokeType::curved,
                                                                       juce::PathStrokeType::rounded));
                    }
                    else
                    {
                        // Polar Sample: folded dot cloud
                        const float invMax = 0.966f / std::max (1.0e-6f, frame.maxDist);
                        const float dotSz = std::max (1.2f, 1.7f * s);
                        g.setColour (aqua.withAlpha (0.86f));
                        for (const auto& pt : frame.samplePoints)
                        {
                            const float sign = pt.y < 0.0f ? -1.0f : 1.0f;
                            const float px = cx + sign * pt.x * invMax * radX;
                            const float py = cy - std::abs (pt.y) * invMax * radY;
                            g.fillEllipse (px - dotSz * 0.5f, py - dotSz * 0.5f, dotSz, dotSz);
                        }
                    }
                }

                // Origin accent dot + caption
                const float origR = std::max (1.6f, 2.3f * s);
                g.setColour (owner.bypassed ? colour::textDim : colour::accent);
                g.fillEllipse (cx - origR, cy - origR, origR * 2.0f, origR * 2.0f);

                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (9.7f * s, 6.5f, 16.0f), Weight::semibold));
                g.drawText (frame.hasSignal ? "VECTORSCOPE" : "NO SIGNAL",
                            juce::Rectangle<float> (r.getX(), mapY (286.0f), r.getWidth(), 14.0f * sy),
                            juce::Justification::centred, false);
            }
            else
            {
                // Lissajous (mode == 2)
                const float cy = mapY (207.0f);
                for (int k = 1; k <= 3; ++k)
                {
                    const float crx = static_cast<float> (k * 26) * sx;
                    const float cry = static_cast<float> (k * 26) * sy;
                    g.setColour (k == 3 ? guideCol : faintCol);
                    g.drawEllipse (cx - crx, cy - cry, crx * 2.0f, cry * 2.0f, 1.0f);
                }

                g.setColour (guideCol);
                g.drawLine (cx - 56.0f * sx, cy - 56.0f * sy, cx + 56.0f * sx, cy + 56.0f * sy, 1.0f);
                g.drawLine (cx - 56.0f * sx, cy + 56.0f * sy, cx + 56.0f * sx, cy - 56.0f * sy, 1.0f);
                g.drawLine (cx, mapY (128.0f), cx, mapY (286.0f), 1.0f);
                g.drawLine (mapX (144.0f), cy, mapX (308.0f), cy, 1.0f);

                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (11.0f * s, 7.0f, 18.0f), Weight::semibold));
                auto drawLbl = [&] (float lx, float ly, const char* txt)
                {
                    g.drawText (txt, juce::Rectangle<float> (mapX (lx) - 14.0f * s, mapY (ly) - 8.0f * s, 28.0f * s, 16.0f * s),
                                juce::Justification::centred, false);
                };
                drawLbl (162.0f, 144.0f, "L");
                drawLbl (290.0f, 144.0f, "R");
                drawLbl (226.0f, 124.0f, "M");
                drawLbl (319.0f, 207.0f, "S");

                if (frame.hasSignal && frame.samplePoints.size() >= 6u)
                {
                    const float invMax = 1.0f / std::max (1.0e-6f, frame.maxDist);
                    const float rx = 77.0f * sx;
                    const float ry = 77.0f * sy;
                    const size_t segCount = 6u;
                    const size_t segLen = frame.samplePoints.size() / segCount;
                    for (size_t seg = 0; seg < segCount; ++seg)
                    {
                        const size_t begin = seg * segLen;
                        const size_t end = (seg + 1u == segCount) ? frame.samplePoints.size() : (begin + segLen);
                        if (end <= begin + 1u)
                            continue;
                        juce::Path p;
                        for (size_t i = begin; i < end; ++i)
                        {
                            const float px = cx + frame.samplePoints[i].x * invMax * rx;
                            const float py = cy - frame.samplePoints[i].y * invMax * ry;
                            if (i == begin) p.startNewSubPath (px, py);
                            else p.lineTo (px, py);
                        }
                        const float alpha = 0.15f + 0.11f * static_cast<float> (seg);
                        g.setColour ((seg == segCount - 1u ? aqua : sky).withAlpha (alpha));
                        g.strokePath (p, juce::PathStrokeType (std::max (0.85f, 1.05f * s),
                                                               juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
                    }
                }
                else
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (std::clamp (9.7f * s, 6.5f, 16.0f), Weight::semibold));
                    g.drawText ("NO SIGNAL",
                                juce::Rectangle<float> (r.getX(), mapY (286.0f), r.getWidth(), 14.0f * sy),
                                juce::Justification::centred, false);
                }
            }
        }

        MrUtilityView& owner;
    };

    // =========================================================================
    // Four-Band Stereo Width & Spectral Silhouette Widget (464, 114, 472x227)
    // =========================================================================
    struct MrUtilityView::BandWidthWidget final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BandWidthWidget (MrUtilityView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Four-band stereo width and frequency spectrum");
            setTooltip ("Drag paired handles horizontally to shape band width; click band names to toggle; drag or click crossover Hz labels");
        }

        [[nodiscard]] float sx() const noexcept { return static_cast<float> (getWidth()) / 472.0f; }
        [[nodiscard]] float sy() const noexcept { return static_cast<float> (getHeight()) / 227.0f; }
        [[nodiscard]] float mapX (float globalX) const noexcept { return (globalX - 464.0f) * sx(); }
        [[nodiscard]] float mapY (float globalY) const noexcept { return (globalY - 114.0f) * sy(); }
        [[nodiscard]] float invX (float localX) const noexcept { return 464.0f + localX / std::max (0.01f, sx()); }
        [[nodiscard]] float invY (float localY) const noexcept { return 114.0f + localY / std::max (0.01f, sy()); }

        [[nodiscard]] std::array<float, 5> currentEdges() const noexcept
        {
            return MrUtilityView::computeBandEdges (
                owner.paramValue (dsp::mrUtility::split1Index),
                owner.paramValue (dsp::mrUtility::split2Index),
                owner.paramValue (dsp::mrUtility::split3Index));
        }

        [[nodiscard]] juce::Rectangle<float> bandToggleRect (int b, const std::array<float, 5>& edges) const noexcept
        {
            const float midY = 0.5f * (edges[static_cast<size_t> (b)] + edges[static_cast<size_t> (b + 1)]);
            return { mapX (473.0f), mapY (midY - 10.0f), 72.0f * sx(), 20.0f * sy() };
        }

        [[nodiscard]] juce::Rectangle<float> bandHandleRect (int b, const std::array<float, 5>& edges) const noexcept
        {
            const float midY = 0.5f * (edges[static_cast<size_t> (b)] + edges[static_cast<size_t> (b + 1)]);
            return { mapX (555.0f), mapY (midY - 11.0f), 290.0f * sx(), 22.0f * sy() };
        }

        [[nodiscard]] juce::Rectangle<float> bandValueRect (int b, const std::array<float, 5>& edges) const noexcept
        {
            const float midY = 0.5f * (edges[static_cast<size_t> (b)] + edges[static_cast<size_t> (b + 1)]);
            return { mapX (859.0f), mapY (midY - 11.0f), 68.0f * sx(), 22.0f * sy() };
        }

        [[nodiscard]] juce::Rectangle<float> splitHitRect (int k, const std::array<float, 5>& edges) const noexcept
        {
            const float y = edges[static_cast<size_t> (k + 1)];
            return { mapX (467.0f), mapY (y - 8.0f), 88.0f * sx(), 16.0f * sy() };
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            if (r.getWidth() < 20.0f || r.getHeight() < 20.0f)
                return;

            const float s = std::min (sx(), sy());
            const float rad = std::clamp (7.0f * s, 3.5f, 12.0f);
            const auto plotCol = plotSurface();
            const auto guideCol = plotGuide();
            const auto faintCol = plotFaint();
            const auto& frame = owner.holdActive ? owner.heldFrame : owner.liveFrame;

            g.setColour (plotCol);
            g.fillRoundedRectangle (r, rad);

            {
                juce::Graphics::ScopedSaveState clipState (g);
                juce::Path clipP;
                clipP.addRoundedRectangle (r.reduced (1.0f), std::max (2.0f, rad - 1.0f));
                g.reduceClipRegion (clipP);

                const auto bounds = currentEdges();
                const float split1Hz = owner.paramValue (dsp::mrUtility::split1Index);
                const float split2Hz = owner.paramValue (dsp::mrUtility::split2Index);
                const float split3Hz = owner.paramValue (dsp::mrUtility::split3Index);
                const bool masterBandOn = owner.paramValue (dsp::mrUtility::bandModeIndex) >= 0.5f;

                // 1. Perspective stereo guide rails
                for (int side : { -1, 1 })
                {
                    for (float a : { 48.0f, 92.0f, 138.0f })
                    {
                        juce::Path rail;
                        rail.startNewSubPath (mapX (700.0f + static_cast<float> (side) * a), mapY (118.0f));
                        rail.lineTo (mapX (700.0f + static_cast<float> (side) * a * 0.74f), mapY (159.0f));
                        rail.lineTo (mapX (700.0f + static_cast<float> (side) * a * 0.74f), mapY (278.0f));
                        rail.lineTo (mapX (700.0f + static_cast<float> (side) * a), mapY (320.0f));
                        g.setColour (guideCol);
                        g.strokePath (rail, juce::PathStrokeType (0.85f));
                    }
                    g.setColour (faintCol);
                    g.drawLine (mapX (700.0f), mapY (159.0f), mapX (700.0f + static_cast<float> (side) * 146.0f), mapY (118.0f), 1.0f);
                    g.drawLine (mapX (700.0f), mapY (278.0f), mapX (700.0f + static_cast<float> (side) * 146.0f), mapY (320.0f), 1.0f);
                }

                // 2. Per-band width region shading
                for (int i = 0; i < 4; ++i)
                {
                    const bool on = masterBandOn && (owner.paramValue (dsp::mrUtility::band1OnIndex + i) >= 0.5f);
                    if (! on)
                        continue;
                    const auto col = owner.bandAccentColour (i);
                    const float w = 16.0f + 61.0f * owner.paramValue (dsp::mrUtility::band1WidthIndex + i);
                    const float topY = bounds[static_cast<size_t> (i + 1)];
                    const float botY = bounds[static_cast<size_t> (i)];
                    const float xL = mapX (700.0f - w);
                    const float xR = mapX (700.0f + w);
                    const float yT = mapY (topY);
                    const float yB = mapY (botY);
                    g.setColour (plotCol.interpolatedWith (col, 0.085f));
                    g.fillRect (xL, yT, xR - xL, yB - yT);
                    g.setColour (plotCol.interpolatedWith (col, 0.36f));
                    g.drawLine (xL, yT + 1.0f, xL, yB - 1.0f, 1.0f);
                    g.drawLine (xR, yT + 1.0f, xR, yB - 1.0f, 1.0f);
                }

                // Center M axis
                g.setColour (guideCol);
                g.drawLine (mapX (700.0f), mapY (117.0f), mapX (700.0f), mapY (320.0f), 1.0f);

                // 3. True post-output centered L/R Hann-FFT spectral silhouette
                if (frame.hasSignal)
                {
                    juce::ColourGradient shapeGrad (colour::band5.withAlpha (0.57f), mapX (700.0f), mapY (118.0f),
                                                    colour::band6.withAlpha (0.42f), mapX (700.0f), mapY (320.0f), false);
                    shapeGrad.addColour (0.333, colour::band3.withAlpha (0.48f));
                    shapeGrad.addColour (0.666, colour::band2.withAlpha (0.48f));

                    for (int side : { -1, 1 })
                    {
                        const auto& spec = (side < 0) ? frame.specL : frame.specR;
                        for (float kScale : { 1.0f, 0.53f })
                        {
                            juce::Path p;
                            p.startNewSubPath (mapX (700.0f), mapY (320.0f));
                            for (int i = 0; i < spectrumPoints; ++i)
                            {
                                const float prev = spec[static_cast<size_t> (std::max (0, i - 1))];
                                const float next = spec[static_cast<size_t> (std::min (spectrumPoints - 1, i + 1))];
                                const float q = (spec[static_cast<size_t> (i)] * 2.0f + prev + next) * 0.25f;
                                const float lx = 700.0f + static_cast<float> (side) * 112.0f * kScale * q;
                                const float ly = MrUtilityView::mapSpectrumIndexToLogicalY (i, split1Hz, split2Hz, split3Hz, bounds);
                                p.lineTo (mapX (lx), mapY (ly));
                            }
                            p.lineTo (mapX (700.0f), mapY (118.0f));
                            p.closeSubPath();

                            if (kScale > 0.9f)
                            {
                                g.setGradientFill (shapeGrad);
                                g.fillPath (p);
                                g.setColour (plotCol.interpolatedWith (colour::text, 0.55f));
                                g.strokePath (p, juce::PathStrokeType (0.85f));
                            }
                            else
                            {
                                g.setColour (colour::text.withAlpha (0.21f));
                                g.fillPath (p);
                            }
                        }
                    }
                }

                // 4. Dashed crossover split lines + draggable/clickable Hz labels
                const float dash[2] { std::max (2.5f, 4.0f * s), std::max (2.5f, 4.0f * s) };
                for (int k = 0; k < 3; ++k)
                {
                    const float ly = bounds[static_cast<size_t> (k + 1)];
                    const float py = mapY (ly);
                    juce::Path ln, dashed;
                    ln.startNewSubPath (mapX (546.0f), py);
                    ln.lineTo (mapX (930.0f), py);
                    juce::PathStrokeType (1.0f).createDashedStroke (dashed, ln, dash, 2);
                    const bool splitFocused = (hasKeyboardFocus (false) && focusedSlot == (4 + k)) || hoverSplit == k;
                    g.setColour (splitFocused ? colour::accent : plotCol.interpolatedWith (colour::text, 0.28f));
                    g.fillPath (dashed);

                    const float hz = owner.paramValue (dsp::mrUtility::split1Index + k);
                    g.setColour (splitFocused ? colour::accent : colour::textDim);
                    g.setFont (monoFont (std::clamp (10.6f * s, 7.0f, 17.0f)));
                    g.drawFittedText (formatHzCompact (hz),
                                      juce::Rectangle<float> (mapX (467.0f), py - 8.0f * sy(), 72.0f * sx(), 16.0f * sy()).toNearestInt(),
                                      juce::Justification::centredRight, 1, 0.72f);

                    juce::Path chev;
                    const float cx = mapX (547.0f);
                    chev.startNewSubPath (cx, py - 3.0f * sy());
                    chev.lineTo (cx + 4.0f * sx(), py);
                    chev.lineTo (cx, py + 3.0f * sy());
                    g.strokePath (chev, juce::PathStrokeType (std::max (0.9f, 1.2f * s),
                                                              juce::PathStrokeType::curved,
                                                              juce::PathStrokeType::rounded));
                }

                // 5. Four band rows: paired mirrored handles + band toggle pills + clickable percentage readouts
                for (int i = 0; i < 4; ++i)
                {
                    const float midY = 0.5f * (bounds[static_cast<size_t> (i)] + bounds[static_cast<size_t> (i + 1)]);
                    const float py = mapY (midY);
                    const bool on = masterBandOn && (owner.paramValue (dsp::mrUtility::band1OnIndex + i) >= 0.5f);
                    const auto col = on ? owner.bandAccentColour (i) : colour::textDim;
                    const float wNorm = owner.paramValue (dsp::mrUtility::band1WidthIndex + i);
                    const float halfSpan = 16.0f + 61.0f * wNorm;
                    const bool rowFocused = hasKeyboardFocus (false) && focusedSlot == i;

                    for (int side : { -1, 1 })
                    {
                        const float xOuter = mapX (700.0f + static_cast<float> (side) * 138.0f);
                        const float xInner = mapX (700.0f + static_cast<float> (side) * 16.0f);
                        const float xKnob  = mapX (700.0f + static_cast<float> (side) * halfSpan);

                        g.setColour (guideCol);
                        g.drawLine (xOuter, py, xInner, py, std::max (1.0f, 1.3f * s));
                        g.setColour (col);
                        g.drawLine (xInner, py, xKnob, py, std::max (1.5f, 2.2f * s));

                        const float outerR = std::max (3.5f, 6.4f * s);
                        const float innerR = std::max (1.5f, 2.7f * s);
                        g.setColour (plotCol);
                        g.fillEllipse (xKnob - outerR, py - outerR, outerR * 2.0f, outerR * 2.0f);
                        g.setColour (rowFocused ? colour::accent : col);
                        g.drawEllipse (xKnob - outerR, py - outerR, outerR * 2.0f, outerR * 2.0f, std::max (1.3f, 1.9f * s));
                        g.setColour (col);
                        g.fillEllipse (xKnob - innerR, py - innerR, innerR * 2.0f, innerR * 2.0f);
                    }

                    // Band toggle pill
                    const auto togR = bandToggleRect (i, bounds);
                    const float pRad = std::clamp (5.0f * s, 2.5f, 8.0f);
                    g.setColour (on ? plotCol.interpolatedWith (col, 0.11f) : colour::control);
                    g.fillRoundedRectangle (togR, pRad);
                    g.setColour (hoverToggle == i ? col : (on ? plotCol.interpolatedWith (col, 0.42f) : cardHairline()));
                    g.drawRoundedRectangle (togR.reduced (0.5f), pRad, 1.0f);

                    const float dotR = std::max (2.0f, 3.1f * s);
                    const float dotX = mapX (483.0f);
                    if (on)
                    {
                        g.setColour (col);
                        g.fillEllipse (dotX - dotR, py - dotR, dotR * 2.0f, dotR * 2.0f);
                    }
                    else
                    {
                        g.setColour (col);
                        g.drawEllipse (dotX - dotR, py - dotR, dotR * 2.0f, dotR * 2.0f, 1.0f);
                    }

                    g.setColour (col);
                    g.setFont (font (std::clamp (11.3f * s, 7.2f, 18.0f), Weight::semibold));
                    g.drawFittedText (kBandNames[static_cast<size_t> (i)],
                                      juce::Rectangle<float> (mapX (490.0f), togR.getY(), 53.0f * sx(), togR.getHeight()).toNearestInt(),
                                      juce::Justification::centredLeft, 1, 0.72f);

                    // Clickable percentage readout pill
                    const auto valR = bandValueRect (i, bounds);
                    g.setColour (colour::control);
                    g.fillRoundedRectangle (valR, pRad);
                    g.setColour (hoverValue == i ? col : cardHairline());
                    g.drawRoundedRectangle (valR.reduced (0.5f), pRad, 1.0f);
                    g.setColour (col);
                    g.setFont (monoFont (std::clamp (12.5f * s, 7.5f, 20.0f)));
                    g.drawFittedText (MrUtilityView::formatParamValue (dsp::mrUtility::band1WidthIndex + i, wNorm),
                                      valR.reduced (2.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.72f);
                }

                // Bottom L / M / R labels
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (10.2f * s, 6.8f, 16.0f), Weight::semibold));
                for (const auto& [lx, lbl] : std::array<std::pair<float, const char*>, 3> {
                         { { 573.0f, "L" }, { 700.0f, "M" }, { 827.0f, "R" } } })
                {
                    g.drawText (lbl, juce::Rectangle<float> (mapX (lx) - 16.0f * s, mapY (324.0f), 32.0f * s, 16.0f * sy()),
                                juce::Justification::centred, false);
                }
            }

            g.setColour (hasKeyboardFocus (false) ? colour::accent : cardHairline());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.5f : 1.0f);
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto edges = currentEdges();
            int nextTog = -1, nextVal = -1, nextSpl = -1;
            bool onHandle = false;
            for (int k = 0; k < 3; ++k)
                if (splitHitRect (k, edges).contains (e.position))
                    nextSpl = k;
            if (nextSpl < 0)
            {
                for (int i = 0; i < 4; ++i)
                {
                    if (bandToggleRect (i, edges).contains (e.position))      nextTog = i;
                    else if (bandValueRect (i, edges).contains (e.position)) nextVal = i;
                    else if (bandHandleRect (i, edges).contains (e.position)) onHandle = true;
                }
            }

            if (nextSpl >= 0)      setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            else if (onHandle)     setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            else if (nextVal >= 0) setMouseCursor (juce::MouseCursor::IBeamCursor);
            else if (nextTog >= 0) setMouseCursor (juce::MouseCursor::PointingHandCursor);
            else                   setMouseCursor (juce::MouseCursor::NormalCursor);

            if (nextTog != hoverToggle || nextVal != hoverValue || nextSpl != hoverSplit)
            {
                hoverToggle = nextTog;
                hoverValue = nextVal;
                hoverSplit = nextSpl;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverToggle != -1 || hoverValue != -1 || hoverSplit != -1)
            {
                hoverToggle = hoverValue = hoverSplit = -1;
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            owner.dismissFloatingEditor();
            dragKind = DragKind::none;
            dragMoved = false;
            dragStartPos = e.position;

            const auto edges = currentEdges();
            // Check split labels first (overlap priority identical to HTML)
            for (int k = 0; k < 3; ++k)
            {
                if (splitHitRect (k, edges).contains (e.position))
                {
                    focusedSlot = 4 + k;
                    dragKind = DragKind::split;
                    dragIndex = k;
                    dragOldValue = owner.paramValue (dsp::mrUtility::split1Index + k);
                    repaint();
                    return;
                }
            }
            for (int i = 0; i < 4; ++i)
            {
                if (bandToggleRect (i, edges).contains (e.position))
                {
                    focusedSlot = i;
                    owner.toggleParam (dsp::mrUtility::band1OnIndex + i);
                    return;
                }
                if (bandValueRect (i, edges).contains (e.position))
                {
                    focusedSlot = i;
                    const auto localR = bandValueRect (i, edges).toNearestInt();
                    owner.showInlineEditorForBandOrSplit (dsp::mrUtility::band1WidthIndex + i,
                                                          localR.translated (getX(), getY()));
                    return;
                }
                if (bandHandleRect (i, edges).contains (e.position))
                {
                    focusedSlot = i;
                    dragKind = DragKind::bandWidth;
                    dragIndex = i;
                    dragSide = invX (e.position.x) < 700.0f ? -1.0f : 1.0f;
                    dragOldValue = owner.paramValue (dsp::mrUtility::band1WidthIndex + i);
                    repaint();
                    return;
                }
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragKind == DragKind::none)
                return;

            const float fineDiv = e.mods.isShiftDown() ? 8.0f : 1.0f;
            if (dragKind == DragKind::bandWidth)
            {
                const float dxLogical = (e.position.x - dragStartPos.x) / std::max (0.01f, sx());
                const float d = dxLogical * dragSide;
                if (! dragMoved && std::abs (d) < 1.2f)
                    return;
                const bool firstMove = ! dragMoved;
                if (firstMove)
                {
                    dragMoved = true;
                    const int pIdx = dsp::mrUtility::band1WidthIndex + dragIndex;
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(),
                                                    owner.effectId, dsp::mrUtility::specs()[static_cast<size_t> (pIdx)].id, true);
                }
                const float nextW = std::clamp (dragOldValue + (d / fineDiv) / 61.0f, 0.0f, 2.0f);
                owner.setBandWidthFromHandle (dragIndex, nextW, firstMove);
            }
            else if (dragKind == DragKind::split)
            {
                const float dyLogical = (dragStartPos.y - e.position.y) / std::max (0.01f, sy());
                if (! dragMoved && std::abs (dyLogical) < 1.5f)
                    return;
                const bool firstMove = ! dragMoved;
                if (firstMove)
                {
                    dragMoved = true;
                    const int pIdx = dsp::mrUtility::split1Index + dragIndex;
                    owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(),
                                                    owner.effectId, dsp::mrUtility::specs()[static_cast<size_t> (pIdx)].id, true);
                }
                const double nextHz = static_cast<double> (dragOldValue) * std::pow (1000.0, static_cast<double> (dyLogical / fineDiv) / 202.0);
                owner.setSplitFrequency (dragIndex, static_cast<float> (nextHz), firstMove);
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragKind == DragKind::split && ! dragMoved)
            {
                // Click without drag opens exact Hz entry
                const auto edges = currentEdges();
                const auto localR = splitHitRect (dragIndex, edges).toNearestInt();
                owner.showInlineEditorForBandOrSplit (dsp::mrUtility::split1Index + dragIndex,
                                                      localR.translated (getX(), getY()));
            }
            else if (dragMoved)
            {
                const int pIdx = (dragKind == DragKind::bandWidth)
                    ? (dsp::mrUtility::band1WidthIndex + dragIndex)
                    : (dsp::mrUtility::split1Index + dragIndex);
                owner.studio.automationGesture (model::AutomationTarget::effectParam, owner.channel(),
                                                owner.effectId, dsp::mrUtility::specs()[static_cast<size_t> (pIdx)].id, false);
            }
            dragKind = DragKind::none;
            dragMoved = false;
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto edges = currentEdges();
            for (int k = 0; k < 3; ++k)
            {
                if (splitHitRect (k, edges).contains (e.position))
                {
                    const auto& sp = dsp::mrUtility::specs()[static_cast<size_t> (dsp::mrUtility::split1Index + k)];
                    owner.setSplitFrequency (k, sp.defaultValue, true);
                    return;
                }
            }
            for (int i = 0; i < 4; ++i)
            {
                if (bandHandleRect (i, edges).contains (e.position))
                {
                    owner.setBandWidthFromHandle (i, 1.0f, true);
                    return;
                }
            }
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::upKey && focusedSlot < 6)
            {
                focusedSlot = (focusedSlot + 1) % 7;
                repaint();
                return true;
            }
            if (k == juce::KeyPress::downKey && focusedSlot > 0)
            {
                focusedSlot = (focusedSlot + 6) % 7;
                repaint();
                return true;
            }

            const bool isBand = focusedSlot < 4;
            const int pIdx = isBand ? (dsp::mrUtility::band1WidthIndex + focusedSlot)
                                    : (dsp::mrUtility::split1Index + (focusedSlot - 4));
            if (k == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (pIdx, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (pIdx, +1, fine);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                const auto& sp = dsp::mrUtility::specs()[static_cast<size_t> (pIdx)];
                if (isBand) owner.setBandWidthFromHandle (focusedSlot, sp.min, true);
                else        owner.setSplitFrequency (focusedSlot - 4, sp.min, true);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                const auto& sp = dsp::mrUtility::specs()[static_cast<size_t> (pIdx)];
                if (isBand) owner.setBandWidthFromHandle (focusedSlot, sp.max, true);
                else        owner.setSplitFrequency (focusedSlot - 4, sp.max, true);
                return true;
            }
            if (k == juce::KeyPress::spaceKey && isBand)
            {
                owner.toggleParam (dsp::mrUtility::band1OnIndex + focusedSlot);
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                const auto edges = currentEdges();
                const auto rLoc = isBand ? bandValueRect (focusedSlot, edges).toNearestInt()
                                         : splitHitRect (focusedSlot - 4, edges).toNearestInt();
                owner.showInlineEditorForBandOrSplit (pIdx, rLoc.translated (getX(), getY()));
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        enum class DragKind { none, bandWidth, split };

        MrUtilityView& owner;
        DragKind dragKind = DragKind::none;
        int dragIndex = 0;
        float dragSide = 1.0f;
        float dragOldValue = 1.0f;
        bool dragMoved = false;
        juce::Point<float> dragStartPos;
        int hoverToggle = -1, hoverValue = -1, hoverSplit = -1;
        int focusedSlot = 0; // 0..3 = bands, 4..6 = splits
    };

    // =========================================================================
    // In-Editor Non-Modal Help Overlay (scrollable, constrained within owner,
    // reads resources/guides/mr-utility.json, NEVER spawns native DialogWindow)
    // =========================================================================
    struct MrUtilityView::HelpOverlay final : public juce::Component
    {
        struct StepCard final : public juce::Component
        {
            StepCard (int num, const model::guides::Step& s) : idx (num), step (s) {}

            [[nodiscard]] int requiredHeight (int width) const
            {
                const float textW = static_cast<float> (std::max (140, width - 28));
                const float bodyH = measureWrappedHeight (juce::String::fromUTF8 (step.body.c_str()), font (type::body), textW);
                const float hintH = step.hint.empty()
                    ? 0.0f
                    : (6.0f + measureWrappedHeight ("Tip: " + juce::String::fromUTF8 (step.hint.c_str()),
                                                    font (type::caption), textW));
                return static_cast<int> (std::ceil (12.0f + 20.0f + 5.0f + bodyH + hintH + 12.0f));
            }

            void paint (juce::Graphics& g) override
            {
                const auto r = getLocalBounds().toFloat().reduced (0.5f);
                g.setColour (colour::raised);
                g.fillRoundedRectangle (r, 8.0f);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (r, 8.0f, 1.0f);

                auto inner = getLocalBounds().reduced (14, 10);
                auto hdr = inner.removeFromTop (20);
                g.setColour (colour::accent);
                g.setFont (monoFont (type::caption));
                g.drawText (juce::String (idx).paddedLeft ('0', 2), hdr.removeFromLeft (26), juce::Justification::centredLeft);

                g.setColour (colour::text);
                g.setFont (font (type::label + 1.0f, Weight::semibold));
                g.drawText (juce::String::fromUTF8 (step.title.c_str()), hdr, juce::Justification::centredLeft, true);

                inner.removeFromTop (5);
                const auto bodyTxt = juce::String::fromUTF8 (step.body.c_str());
                const float bodyH = measureWrappedHeight (bodyTxt, font (type::body), static_cast<float> (inner.getWidth()));
                drawWrappedText (g, bodyTxt, font (type::body), colour::textDim,
                                 inner.removeFromTop (static_cast<int> (std::ceil (bodyH))).toFloat());

                if (! step.hint.empty())
                {
                    inner.removeFromTop (6);
                    drawWrappedText (g, "Tip: " + juce::String::fromUTF8 (step.hint.c_str()),
                                     font (type::caption, Weight::medium), colour::accent, inner.toFloat());
                }
            }

            int idx = 1;
            model::guides::Step step;
        };

        struct CardList final : public juce::Component
        {
            juce::OwnedArray<StepCard> cards;
            void layoutCards (int width)
            {
                const int w = std::max (180, width);
                int y = 0;
                for (auto* c : cards)
                {
                    const int h = c->requiredHeight (w);
                    c->setBounds (0, y, w, h);
                    y += h + 8;
                }
                setSize (w, std::max (80, y));
            }
        };

        explicit HelpOverlay (MrUtilityView& o) : owner (o), list (std::make_unique<CardList>())
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Utility Help guide");

            closeBtn.setTooltip ("Close Help (Esc)");
            closeBtn.onClick = [this] { owner.setHelpOpen (false); };
            addAndMakeVisible (closeBtn);

            if (const auto* g = guides::find ("mr-utility"))
            {
                title = juce::String::fromUTF8 (g->title.c_str());
                summary = juce::String::fromUTF8 (g->summary.c_str());
                int n = 1;
                for (const auto& st : g->steps)
                {
                    auto* card = list->cards.add (new StepCard (n++, st));
                    list->addAndMakeVisible (card);
                }
            }
            else
            {
                title = "Mr Utility v5.1";
                summary = "Calibrated stereo utility with vectorscope, four-band side width, Stereoize, and polarity tools.";
            }

            viewport.setViewedComponent (list.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (14, 10);
            auto topRow = hdr.removeFromTop (26);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText (title, topRow.withTrimmedRight (76), juce::Justification::centredLeft, true);

            if (getHeight() >= 220)
            {
                hdr.removeFromTop (2);
                drawWrappedText (g, summary, font (type::caption), colour::textDim, hdr.removeFromTop (32).toFloat());
            }

            const int divY = getHeight() >= 220 ? 72 : 42;
            g.setColour (colour::hairline);
            g.fillRect (12, divY, getWidth() - 24, 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (26);
            closeBtn.setBounds (hdr.removeFromRight (68));
            const int topPad = getHeight() >= 220 ? 78 : 48;
            auto body = getLocalBounds().reduced (12, 10).withTrimmedTop (topPad - 10);
            viewport.setBounds (body);
            list->layoutCards (std::max (180, body.getWidth() - viewport.getScrollBarThickness() - 4));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.setHelpOpen (false);
                return true;
            }
            return false;
        }

        MrUtilityView& owner;
        juce::String title, summary;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<CardList> list;
    };

    // =========================================================================
    // In-Editor Non-Modal Save / Delete User Preset Overlay (constrained to owner)
    // =========================================================================
    struct MrUtilityView::PresetDialogOverlay final : public juce::Component
    {
        enum class Mode { save, confirmDelete };

        explicit PresetDialogOverlay (MrUtilityView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            nameEdit.setMultiLine (false);
            nameEdit.setReturnKeyStartsNewLine (false);
            nameEdit.setTextToShowWhenEmpty ("My stereo image", colour::textFaint);
            nameEdit.onReturnKey = [this] { handlePrimary(); };
            nameEdit.onEscapeKey = [this] { setVisible (false); };
            addChildComponent (nameEdit);

            cancelBtn.onClick = [this] { setVisible (false); owner.repaint(); };
            primaryBtn.onClick = [this] { handlePrimary(); };
            addAndMakeVisible (cancelBtn);
            addAndMakeVisible (primaryBtn);
        }

        void openSave()
        {
            mode = Mode::save;
            statusMsg = "Saved to your Mr Music Studio user preset library.";
            nameEdit.setText ({}, false);
            nameEdit.setVisible (true);
            primaryBtn.setButtonText ("Save");
            setVisible (true);
            toFront (true);
            resized();
            nameEdit.grabKeyboardFocus();
            repaint();
        }

        void openDelete (const juce::String& targetName)
        {
            mode = Mode::confirmDelete;
            deleteTargetName = targetName;
            statusMsg = "Remove \"" + targetName + "\" from your user library? Current settings stay intact.";
            nameEdit.setVisible (false);
            primaryBtn.setButtonText ("Delete");
            setVisible (true);
            toFront (true);
            resized();
            cancelBtn.grabKeyboardFocus();
            repaint();
        }

        void handlePrimary()
        {
            if (mode == Mode::save)
            {
                const auto name = nameEdit.getText().trim();
                if (name.isEmpty())
                {
                    statusMsg = "Enter a preset name.";
                    repaint();
                    return;
                }
                if (owner.saveUserPresetByName (name))
                {
                    setVisible (false);
                    owner.repaint();
                }
                else
                {
                    statusMsg = "Could not save preset. Choose a different name.";
                    repaint();
                }
            }
            else
            {
                (void) owner.deleteCurrentUserPreset();
                setVisible (false);
                owner.repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto inner = getLocalBounds().reduced (16, 12);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText (mode == Mode::save ? "Save user preset" : "Delete user preset",
                        inner.removeFromTop (24), juce::Justification::centredLeft, true);

            inner.removeFromTop (mode == Mode::save ? 38 : 6);
            drawWrappedText (g, statusMsg, font (type::caption), colour::textDim,
                             inner.withTrimmedBottom (34).toFloat());
        }

        void resized() override
        {
            auto inner = getLocalBounds().reduced (16, 12);
            inner.removeFromTop (28);
            if (mode == Mode::save)
            {
                nameEdit.setFont (font (type::body));
                nameEdit.setColour (juce::TextEditor::backgroundColourId, colour::control);
                nameEdit.setColour (juce::TextEditor::textColourId, colour::text);
                nameEdit.setColour (juce::TextEditor::outlineColourId, colour::line);
                nameEdit.setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
                nameEdit.setBounds (inner.removeFromTop (28));
            }
            auto actions = getLocalBounds().reduced (16, 12).removeFromBottom (28);
            primaryBtn.setBounds (actions.removeFromRight (82));
            actions.removeFromRight (8);
            cancelBtn.setBounds (actions.removeFromRight (82));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                setVisible (false);
                owner.repaint();
                return true;
            }
            return false;
        }

        MrUtilityView& owner;
        Mode mode = Mode::save;
        juce::String deleteTargetName;
        juce::String statusMsg;
        juce::TextEditor nameEdit;
        juce::TextButton cancelBtn { "Cancel" };
        juce::TextButton primaryBtn { "Save" };
    };

    // =========================================================================
    // Constructor / Destructor
    // =========================================================================
    MrUtilityView::MrUtilityView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        const auto& specs = dsp::mrUtility::specs();
        for (size_t i = 0; i < specs.size() && i < cachedParams.size(); ++i)
            cachedParams[i] = specs[i].defaultValue;

        {
            juce::PropertiesFile props (setup::appSettingsOptions());
            reducedMotion = props.getBoolValue (setup::key::reducedMotion, false);
        }

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);
        scratchSnapshot = std::make_unique<dsp::mrUtility::AnalyzerSnapshot>();

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrUtility, baseWidth, baseHeight);
        chrome->setCompact588Layout (true);
        chrome->onScaleRequested = [this] (float next) { if (onScaleRequested) onScaleRequested (next); };
        chrome->onSaveDefaultScale = [] (float next) { MrUtilityView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [this]
        {
            MrUtilityView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrUtilityView::defaultScale);
        };
        chrome->attachToHost();

        // Add all custom body & footer controls at z-index 0 so ControlsDrawer sits cleanly on top
        for (int i = 0; i < 3; ++i)
        {
            scopeModeBtns[static_cast<size_t> (i)] = std::make_unique<ModeButton> (*this, kScopeNames[static_cast<size_t> (i)]);
            scopeModeBtns[static_cast<size_t> (i)]->onClick = [this, i] { setScopeMode (i); };
            addAndMakeVisible (*scopeModeBtns[static_cast<size_t> (i)], 0);
        }
        scopeModeBtns[0]->setTooltip ("Polar Sample vectorscope (folds negative mid half-cycles upward)");
        scopeModeBtns[1]->setTooltip ("Polar Level vectorscope (angular peak envelope and inner energy trace)");
        scopeModeBtns[2]->setTooltip ("Lissajous signed stereo scope (vertical = mono, horizontal = out of phase)");

        holdBtn = std::make_unique<ModeButton> (*this, "Hold");
        holdBtn->setTooltip ("Freeze Vectorscope and spectral plots while Correlation and peak meters stay live");
        holdBtn->onClick = [this] { setHold (! holdActive); };
        addAndMakeVisible (*holdBtn, 0);

        vectorscopeWidget = std::make_unique<VectorscopeWidget> (*this);
        addAndMakeVisible (*vectorscopeWidget, 0);

        bandMasterSwitch = std::make_unique<MiniSwitch> (*this, "Band width");
        bandMasterSwitch->setTooltip ("Enable or bypass all four frequency band side multipliers");
        bandMasterSwitch->onClick = [this] { toggleParam (dsp::mrUtility::bandModeIndex); };
        addAndMakeVisible (*bandMasterSwitch, 0);

        resetBandsBtn = std::make_unique<FooterIconButton> (*this, "Reset bands", FooterIconButton::Glyph::restoreRight);
        resetBandsBtn->setTooltip ("Reset band enable, four band widths, per-band switches and crossover splits (one undo step)");
        resetBandsBtn->onClick = [this] { resetBandsToDefault(); };
        addAndMakeVisible (*resetBandsBtn, 0);

        bandWidthWidget = std::make_unique<BandWidthWidget> (*this);
        addAndMakeVisible (*bandWidthWidget, 0);

        for (int slot = 0; slot < 5; ++slot)
        {
            const int pIdx = kDialParamIndices[static_cast<size_t> (slot)];
            auto& dial = dials[static_cast<size_t> (slot)];
            dial.getProperties().set ("utilSlot", slot);
            dial.getProperties().set ("utilEnabled", true);
            dial.setLookAndFeel (knobLnf.get());
            wireDial (dial, pIdx);

            auto& ro = dialReadouts[static_cast<size_t> (slot)];
            ro = std::make_unique<ValueReadout> (*this, pIdx);
            addAndMakeVisible (*ro, 0);
        }

        stereoizeSwitch = std::make_unique<MiniSwitch> (*this, "Stereoize");
        stereoizeSwitch->setTooltip ("Add delayed high-passed mid content to side only (center remains undelayed)");
        stereoizeSwitch->onClick = [this] { toggleParam (dsp::mrUtility::stereoizeIndex); };
        addAndMakeVisible (*stereoizeSwitch, 0);

        for (int i = 0; i < 4; ++i)
        {
            const int pIdx = dsp::mrUtility::invertLIndex + i;
            auto& btn = phaseBtns[static_cast<size_t> (i)];
            btn = std::make_unique<PillActionButton> (*this, kPhaseNames[static_cast<size_t> (i)]);
            btn->setClickingTogglesState (false);
            btn->onClick = [this, pIdx] { toggleParam (pIdx); };
            addAndMakeVisible (*btn, 0);
        }
        phaseBtns[0]->setTooltip ("Invert left channel polarity before channel swap (5 ms glide)");
        phaseBtns[1]->setTooltip ("Invert right channel polarity before channel swap (5 ms glide)");
        phaseBtns[2]->setTooltip ("Collapse all side content to mono before Balance (preserves stored width and Stereoize)");
        phaseBtns[3]->setTooltip ("Swap left and right channels after input polarity (5 ms glide)");

        initBtn = std::make_unique<FooterIconButton> (*this, "Init", FooterIconButton::Glyph::none);
        initBtn->setTooltip ("Reset active bank to Unity Neutral defaults (one undo step)");
        initBtn->onClick = [this] { initBankToDefault(); };
        addAndMakeVisible (*initBtn, 0);

        saveBtn = std::make_unique<FooterIconButton> (*this, "Save", FooterIconButton::Glyph::save);
        saveBtn->setTooltip ("Save current settings as a user preset");
        saveBtn->onClick = [this] { openSavePresetOverlay(); };
        addAndMakeVisible (*saveBtn, 0);

        deleteBtn = std::make_unique<FooterIconButton> (*this, "Delete", FooterIconButton::Glyph::none);
        deleteBtn->setTooltip ("Delete the currently matched user preset");
        deleteBtn->onClick = [this] { openDeletePresetOverlay(); };
        addAndMakeVisible (*deleteBtn, 0);

        helpBtn = std::make_unique<FooterIconButton> (*this, "Help", FooterIconButton::Glyph::info, true);
        helpBtn->setTooltip ("Open Mr Utility v5.1 guide (F1)");
        helpBtn->onClick = [this] { setHelpOpen (! isHelpOpen()); };
        addAndMakeVisible (*helpBtn, 0);

        undoBtn = std::make_unique<FooterIconButton> (*this, "Undo", FooterIconButton::Glyph::undo, true);
        undoBtn->setTooltip ("Undo (Ctrl+Z)");
        undoBtn->onClick = [this] { if (studio.canUndo()) studio.undo(); };
        addAndMakeVisible (*undoBtn, 0);

        redoBtn = std::make_unique<FooterIconButton> (*this, "Redo", FooterIconButton::Glyph::redo, true);
        redoBtn->setTooltip ("Redo (Ctrl+Shift+Z)");
        redoBtn->onClick = [this] { if (studio.canRedo()) studio.redo(); };
        addAndMakeVisible (*redoBtn, 0);

        // In-editor overlays added above body & chrome
        helpOverlay = std::make_unique<HelpOverlay> (*this);
        addChildComponent (*helpOverlay);

        presetOverlay = std::make_unique<PresetDialogOverlay> (*this);
        addChildComponent (*presetOverlay);

        studio.addListener (this);
        refresh();
        updateTimerCadence();
    }

    MrUtilityView::~MrUtilityView()
    {
        stopTimer();
        studio.removeListener (this);
        for (auto& d : dials)
            d.setLookAndFeel (nullptr);
    }

    // =========================================================================
    // Layout & Model Helpers
    // =========================================================================
    MrUtilityView::LayoutTransform MrUtilityView::computeLayout (juce::Rectangle<int> bounds) const noexcept
    {
        LayoutTransform lt;
        lt.ox = static_cast<float> (bounds.getX());
        lt.oy = static_cast<float> (bounds.getY());
        lt.sx = static_cast<float> (std::max (1, bounds.getWidth())) / static_cast<float> (baseWidth);
        lt.sy = static_cast<float> (std::max (1, bounds.getHeight())) / static_cast<float> (baseHeight);
        lt.s  = std::min (lt.sx, lt.sy);
        return lt;
    }

    model::Effect* MrUtilityView::effect() const
    {
        return studio.project().findEffect (effectId);
    }

    int MrUtilityView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    juce::String MrUtilityView::channelDisplayLabel() const
    {
        const int ch = channel();
        if (ch <= 0)
            return "Master";
        const auto& mixer = studio.project().mixer;
        if (ch < static_cast<int> (mixer.size()))
            return "Ch " + juce::String (ch) + " " + juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str());
        return "Ch " + juce::String (ch);
    }

    float MrUtilityView::paramValue (int paramIndex) const noexcept
    {
        if (paramIndex < 0 || paramIndex >= dsp::mrUtility::paramCount)
            return 0.0f;
        return cachedParams[static_cast<size_t> (paramIndex)];
    }

    juce::Colour MrUtilityView::semanticColourForParam (int paramIndex) const noexcept
    {
        switch (paramIndex)
        {
            case dsp::mrUtility::gainDbIndex:     return colour::band3;
            case dsp::mrUtility::widthIndex:      return colour::accent;
            case dsp::mrUtility::balanceIndex:    return colour::band5;
            case dsp::mrUtility::amountIndex:
            case dsp::mrUtility::delayMsIndex:    return colour::band2;
            case dsp::mrUtility::band1WidthIndex: return colour::band6;
            case dsp::mrUtility::band2WidthIndex: return colour::band2;
            case dsp::mrUtility::band3WidthIndex: return colour::band3;
            case dsp::mrUtility::band4WidthIndex: return colour::band5;
            default:                              return colour::accent;
        }
    }

    juce::Colour MrUtilityView::bandAccentColour (int bandIndex) const noexcept
    {
        switch (bandIndex)
        {
            case 0:  return colour::band6; // Bass (gold)
            case 1:  return colour::band2; // Low mid (violet)
            case 2:  return colour::band3; // High mid (blue)
            case 3:  return colour::band5; // Air (aqua)
            default: return colour::accent;
        }
    }

    juce::Colour MrUtilityView::readableAccent (juce::Colour base) const noexcept
    {
        const auto& lk = currentLook();
        return base.interpolatedWith (colour::text, lk.dark ? 0.20f : 0.45f);
    }

    juce::Colour MrUtilityView::correlationColour (float corr, bool activeSignal) const noexcept
    {
        if (! activeSignal)
            return colour::textDim;
        if (corr >= 0.2f)
            return colour::success;
        if (corr >= -0.2f)
            return colour::band6;
        return colour::danger;
    }

    juce::String MrUtilityView::phaseStatusText() const
    {
        if (bypassed)
            return "Bypassed";
        if (! liveHasSignal)
            return "No signal";
        if (liveCorrelation < -0.2f)
            return "Check phase";
        if (liveCorrelation < 0.2f)
            return "Low correlation";
        if (paramValue (dsp::mrUtility::monoIndex) >= 0.5f || paramValue (dsp::mrUtility::widthIndex) <= 1.0e-5f)
            return "Mono fold";
        return "Stereo output";
    }

    juce::Colour MrUtilityView::phaseStatusColour() const noexcept
    {
        if (bypassed)
            return colour::textDim;
        return correlationColour (liveCorrelation, liveHasSignal);
    }

    void MrUtilityView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrUtilityView::wireDial (juce::Slider& dial, int paramIndex)
    {
        const auto& sp = dsp::mrUtility::specs()[static_cast<size_t> (paramIndex)];
        dial.setSliderStyle (juce::Slider::RotaryVerticalDrag);
        dial.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        dial.setRotaryParameters (kStartAngle, kEndAngle, true);
        dial.setRange (sp.min, sp.max, 0.0);
        dial.setDoubleClickReturnValue (true, sp.defaultValue);
        dial.setVelocityBasedMode (false);
        dial.setMouseDragSensitivity (162);
        dial.setTitle (sp.name);
        dial.setTooltip (juce::String (sp.name) + " (drag vertically, Shift fine, double-click resets)");
        dial.setWantsKeyboardFocus (true);
        dial.onDragStart = [this, id = sp.id]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, id, true);
        };
        dial.onDragEnd = [this, id = sp.id]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, id, false);
        };
        dial.onValueChange = [this, &dial, id = sp.id, paramIndex]
        {
            const float v = static_cast<float> (dial.getValue());
            cachedParams[static_cast<size_t> (paramIndex)] = v;
            edit ([id, v] (model::Effect& e) { e.params[id] = v; }, false);
        };
        addAndMakeVisible (dial, 0);
    }

    void MrUtilityView::stepParamByKey (int paramIndex, int deltaSteps, bool fine)
    {
        const auto& specs = dsp::mrUtility::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        if (sp.toggle)
        {
            toggleParam (paramIndex);
            return;
        }
        double cur = static_cast<double> (paramValue (paramIndex));
        double step = 0.5;
        if (paramIndex == dsp::mrUtility::gainDbIndex)
            step = fine ? 0.1 : 0.5;
        else if (paramIndex == dsp::mrUtility::delayMsIndex)
            step = fine ? 0.1 : 1.0;
        else if (paramIndex >= dsp::mrUtility::split1Index)
            step = fine ? 1.0 : std::max (5.0, std::round (cur * 0.025));
        else
            step = fine ? 0.001 : 0.01;

        const float next = static_cast<float> (std::clamp (cur + static_cast<double> (deltaSteps) * step,
                                                           static_cast<double> (sp.min),
                                                           static_cast<double> (sp.max)));
        if (paramIndex >= dsp::mrUtility::band1WidthIndex && paramIndex <= dsp::mrUtility::band4WidthIndex)
            setBandWidthFromHandle (paramIndex - dsp::mrUtility::band1WidthIndex, next, true);
        else if (paramIndex >= dsp::mrUtility::split1Index && paramIndex <= dsp::mrUtility::split3Index)
            setSplitFrequency (paramIndex - dsp::mrUtility::split1Index, next, true);
        else
            edit ([id = sp.id, next] (model::Effect& e) { e.params[id] = next; }, true);
    }

    void MrUtilityView::showInlineEditorForBandOrSplit (int paramIndex, juce::Rectangle<int> anchorInView)
    {
        if (floatingEditor == nullptr)
        {
            floatingEditor = std::make_unique<juce::TextEditor>();
            floatingEditor->setMultiLine (false);
            floatingEditor->setReturnKeyStartsNewLine (false);
            floatingEditor->setJustification (juce::Justification::centred);
            floatingEditor->setBorder (juce::BorderSize<int> (0));
            floatingEditor->onReturnKey = [this]
            {
                const int idx = floatingParamIndex;
                const auto entered = floatingEditor->getText();
                dismissFloatingEditor();
                if (idx >= 0)
                    (void) commitValueText (idx, entered);
            };
            floatingEditor->onEscapeKey = [this] { dismissFloatingEditor(); };
            floatingEditor->onFocusLost = [this]
            {
                if (floatingEditor != nullptr && floatingEditor->isVisible())
                {
                    const int idx = floatingParamIndex;
                    const auto entered = floatingEditor->getText();
                    dismissFloatingEditor();
                    if (idx >= 0)
                        (void) commitValueText (idx, entered);
                }
            };
            addChildComponent (*floatingEditor);
        }

        floatingParamIndex = paramIndex;
        const float s = currentScale();
        floatingEditor->setFont (monoFont (std::clamp (12.0f * s, 8.0f, 19.0f)));
        floatingEditor->setColour (juce::TextEditor::backgroundColourId, plotSurface());
        floatingEditor->setColour (juce::TextEditor::textColourId, colour::text);
        floatingEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
        floatingEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
        floatingEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
        floatingEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);

        auto box = anchorInView.expanded (2, 1);
        box = box.constrainedWithin (getLocalBounds().reduced (4));
        floatingEditor->setBounds (box);

        const float cur = paramValue (paramIndex);
        if (paramIndex >= dsp::mrUtility::split1Index)
            floatingEditor->setText (juce::String (juce::roundToInt (cur)), false);
        else
            floatingEditor->setText (juce::String (juce::roundToInt (cur * 100.0f)), false);

        floatingEditor->setVisible (true);
        floatingEditor->toFront (true);
        floatingEditor->grabKeyboardFocus();
        floatingEditor->selectAll();
    }

    void MrUtilityView::dismissFloatingEditor()
    {
        floatingParamIndex = -1;
        if (floatingEditor != nullptr)
            floatingEditor->setVisible (false);
    }

    // =========================================================================
    // Public Actions & Parameter Commits
    // =========================================================================
    bool MrUtilityView::commitValueText (int paramIndex, const juce::String& text)
    {
        const auto& specs = dsp::mrUtility::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return false;

        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const auto trimmed = text.trim().toLowerCase();
        if (trimmed.isEmpty())
            return false;

        if (sp.toggle)
        {
            float val = -1.0f;
            if (trimmed == "on" || trimmed == "1" || trimmed == "true" || trimmed == "yes")
                val = 1.0f;
            else if (trimmed == "off" || trimmed == "0" || trimmed == "false" || trimmed == "no")
                val = 0.0f;
            else
                return false;
            edit ([id = sp.id, val] (model::Effect& e) { e.params[id] = val; }, true);
            return true;
        }

        double parsed = 0.0;
        if (paramIndex == dsp::mrUtility::balanceIndex)
        {
            if (trimmed == "c" || trimmed == "center" || trimmed == "centre")
            {
                parsed = 0.0;
            }
            else
            {
                double sign = 1.0;
                juce::String body = trimmed;
                if (body.startsWith ("l"))
                {
                    sign = -1.0;
                    body = body.substring (1).trim();
                }
                else if (body.startsWith ("r"))
                {
                    sign = 1.0;
                    body = body.substring (1).trim();
                }
                bool hadK = false;
                double num = 0.0;
                if (! parseNumericToken (body, num, hadK))
                    return false;
                if (trimmed.startsWith ("l") || trimmed.startsWith ("r"))
                    parsed = sign * std::abs (num) * 0.01;
                else
                    parsed = num * 0.01;
            }
        }
        else
        {
            bool hadK = false;
            double num = 0.0;
            if (! parseNumericToken (trimmed, num, hadK))
                return false;
            if (paramIndex >= dsp::mrUtility::split1Index)
                parsed = hadK ? (num * 1000.0) : num;
            else if (std::string_view (sp.unit) == "%")
                parsed = num * 0.01;
            else
                parsed = num;
        }

        const float clamped = std::clamp (static_cast<float> (parsed), sp.min, sp.max);
        if (paramIndex >= dsp::mrUtility::band1WidthIndex && paramIndex <= dsp::mrUtility::band4WidthIndex)
            setBandWidthFromHandle (paramIndex - dsp::mrUtility::band1WidthIndex, clamped, true);
        else if (paramIndex >= dsp::mrUtility::split1Index && paramIndex <= dsp::mrUtility::split3Index)
            setSplitFrequency (paramIndex - dsp::mrUtility::split1Index, clamped, true);
        else
            edit ([id = sp.id, clamped] (model::Effect& e) { e.params[id] = clamped; }, true);
        return true;
    }

    void MrUtilityView::resetBandsToDefault()
    {
        const auto& specs = dsp::mrUtility::specs();
        edit ([&specs] (model::Effect& e)
        {
            for (int i = dsp::mrUtility::bandModeIndex; i <= dsp::mrUtility::split3Index; ++i)
                e.params[specs[static_cast<size_t> (i)].id] = specs[static_cast<size_t> (i)].defaultValue;
        }, true);
    }

    void MrUtilityView::initBankToDefault()
    {
        if (chrome != nullptr)
            chrome->initToDefaults();
    }

    void MrUtilityView::setBandWidthFromHandle (int bandIdx, float width, bool checkpoint)
    {
        if (bandIdx < 0 || bandIdx >= 4)
            return;
        const auto& specs = dsp::mrUtility::specs();
        const float clamped = std::clamp (width, 0.0f, 2.0f);
        const char* wId = specs[static_cast<size_t> (dsp::mrUtility::band1WidthIndex + bandIdx)].id;
        const char* onId = specs[static_cast<size_t> (dsp::mrUtility::band1OnIndex + bandIdx)].id;
        const char* modeId = specs[static_cast<size_t> (dsp::mrUtility::bandModeIndex)].id;

        edit ([wId, onId, modeId, clamped] (model::Effect& e)
        {
            e.params[modeId] = 1.0f;
            e.params[onId] = 1.0f;
            e.params[wId] = clamped;
        }, checkpoint);
    }

    void MrUtilityView::setSplitFrequency (int splitIdx, float hz, bool checkpoint)
    {
        if (splitIdx < 0 || splitIdx >= 3)
            return;
        const auto& sp = dsp::mrUtility::specs()[static_cast<size_t> (dsp::mrUtility::split1Index + splitIdx)];
        const float clamped = std::clamp (std::round (hz), sp.min, sp.max);
        edit ([id = sp.id, clamped] (model::Effect& e) { e.params[id] = clamped; }, checkpoint);
    }

    void MrUtilityView::toggleParam (int paramIndex)
    {
        const auto& specs = dsp::mrUtility::specs();
        if (paramIndex < 0 || paramIndex >= static_cast<int> (specs.size()))
            return;
        const auto& sp = specs[static_cast<size_t> (paramIndex)];
        const float next = paramValue (paramIndex) >= 0.5f ? 0.0f : 1.0f;
        edit ([id = sp.id, next] (model::Effect& e) { e.params[id] = next; }, true);
    }

    void MrUtilityView::setScopeMode (int mode)
    {
        const int clamped = std::clamp (mode, 0, 2);
        if (currentScopeMode != clamped)
        {
            currentScopeMode = clamped;
            for (int i = 0; i < 3; ++i)
                scopeModeBtns[static_cast<size_t> (i)]->setActive (i == currentScopeMode);
            if (vectorscopeWidget != nullptr)
                vectorscopeWidget->repaint();
        }
    }

    void MrUtilityView::setHold (bool shouldHold)
    {
        if (holdActive == shouldHold)
            return;
        holdActive = shouldHold;
        if (holdActive)
            heldFrame = liveFrame;
        if (holdBtn != nullptr)
        {
            holdBtn->setButtonText (holdActive ? "Held" : "Hold");
            holdBtn->setActive (holdActive);
        }
        if (vectorscopeWidget != nullptr)
            vectorscopeWidget->repaint();
        if (bandWidthWidget != nullptr)
            bandWidthWidget->repaint();
    }

    void MrUtilityView::setReducedMotion (bool reduced)
    {
        if (reducedMotion != reduced)
        {
            reducedMotion = reduced;
            updateTimerCadence();
        }
    }

    void MrUtilityView::setPreviewSnapshotForTest (const dsp::mrUtility::AnalyzerSnapshot& snapshot)
    {
        if (previewOverride == nullptr)
            previewOverride = std::make_unique<dsp::mrUtility::AnalyzerSnapshot>();
        *previewOverride = snapshot;
        liveHasSignal = snapshot.hasSignal;
        liveCorrelation = snapshot.correlation;
        livePeakL = snapshot.peakL;
        livePeakR = snapshot.peakR;
        rebuildAnalyzerFrame (snapshot, liveFrame);
        if (! holdActive)
            heldFrame = liveFrame;
        repaint();
        if (vectorscopeWidget != nullptr) vectorscopeWidget->repaint();
        if (bandWidthWidget != nullptr)   bandWidthWidget->repaint();
    }

    void MrUtilityView::clearPreviewSnapshotForTest()
    {
        previewOverride.reset();
        lastSampleCounter = 0u;
        pollLiveTelemetry();
        repaint();
    }

    void MrUtilityView::selectBank (int bankIndex)         { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrUtilityView::copyActiveBankToOther()            { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrUtilityView::restoreActiveBankToPreset()        { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrUtilityView::activeBankIndex() const noexcept    { return chrome != nullptr ? chrome->activeBankIndex() : 0; }
    void MrUtilityView::setControlsDrawerOpen (bool open)  { if (chrome != nullptr) chrome->setControlsDrawerOpen (open); }
    bool MrUtilityView::isControlsDrawerOpen() const noexcept { return chrome != nullptr && chrome->isControlsDrawerOpen(); }
    int MrUtilityView::controlsDrawerParamCount() const noexcept { return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0; }
    juce::String MrUtilityView::currentPresetLabel() const { return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default"); }

    void MrUtilityView::setHelpOpen (bool open)
    {
        if (helpOverlay == nullptr)
            return;
        if (open && presetOverlay != nullptr)
            presetOverlay->setVisible (false);
        helpOverlay->setVisible (open);
        if (open)
        {
            resized();
            helpOverlay->toFront (true);
            helpOverlay->grabKeyboardFocus();
        }
        repaint();
    }

    bool MrUtilityView::isHelpOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    void MrUtilityView::openSavePresetOverlay()
    {
        if (presetOverlay == nullptr)
            return;
        setHelpOpen (false);
        presetOverlay->openSave();
    }

    void MrUtilityView::openDeletePresetOverlay()
    {
        if (presetOverlay == nullptr || chrome == nullptr)
            return;
        const auto name = chrome->activeUserPresetName();
        if (name.isEmpty())
            return;
        setHelpOpen (false);
        presetOverlay->openDelete (name);
    }

    bool MrUtilityView::isSavePresetOverlayOpen() const noexcept
    {
        return presetOverlay != nullptr && presetOverlay->isVisible();
    }

    bool MrUtilityView::saveUserPresetByName (const juce::String& name)
    {
        const auto trimmed = name.trim();
        if (trimmed.isEmpty())
            return false;
        const auto* e = effect();
        if (e == nullptr)
            return false;

        effectPresets::UserPreset up;
        up.type = dsp::EffectType::mrUtility;
        up.name = trimmed;
        up.description = "User preset";
        const auto& specs = dsp::mrUtility::specs();
        for (const auto& sp : specs)
        {
            const auto it = e->params.find (sp.id);
            up.params[sp.id] = it != e->params.end() ? it->second : sp.defaultValue;
        }

        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrUtility);
        const auto res = effectPresets::save (folder, up);
        if (res.failed())
            return false;
        if (chrome != nullptr)
            chrome->reloadPresetsAndRefresh();
        refresh();
        return true;
    }

    bool MrUtilityView::deleteCurrentUserPreset()
    {
        if (chrome == nullptr)
            return false;
        const auto file = chrome->activeUserPresetFile();
        if (! file.existsAsFile())
            return false;
        const bool ok = file.deleteFile();
        chrome->reloadPresetsAndRefresh();
        refresh();
        return ok;
    }

    // =========================================================================
    // Geometry Queries
    // =========================================================================
    juce::Rectangle<int> MrUtilityView::vectorscopeCardBounds() const noexcept { return computeLayout (getLocalBounds()).rectI (12.0f, 69.0f, 428.0f, 283.0f); }
    juce::Rectangle<int> MrUtilityView::bandWidthCardBounds() const noexcept   { return computeLayout (getLocalBounds()).rectI (452.0f, 69.0f, 496.0f, 283.0f); }
    juce::Rectangle<int> MrUtilityView::masterCardBounds() const noexcept      { return computeLayout (getLocalBounds()).rectI (12.0f, 363.0f, 428.0f, 175.0f); }
    juce::Rectangle<int> MrUtilityView::stereoizeCardBounds() const noexcept   { return computeLayout (getLocalBounds()).rectI (452.0f, 363.0f, 192.0f, 175.0f); }
    juce::Rectangle<int> MrUtilityView::phaseCardBounds() const noexcept       { return computeLayout (getLocalBounds()).rectI (656.0f, 363.0f, 292.0f, 175.0f); }
    juce::Rectangle<int> MrUtilityView::helpButtonBounds() const noexcept      { return helpBtn != nullptr ? helpBtn->getBounds() : juce::Rectangle<int>(); }

    // =========================================================================
    // Telemetry & Analyzer Pipeline (Strictly Off Audio Thread)
    // =========================================================================
    void MrUtilityView::rebuildAnalyzerFrame (const dsp::mrUtility::AnalyzerSnapshot& snap, AnalyzerFrame& dst) const
    {
        dst.hasSignal = snap.hasSignal;
        dst.polarLevels.fill (0.0f);
        dst.polarEnergy.fill (0.0f);
        dst.specL.fill (0.0f);
        dst.specR.fill (0.0f);
        dst.samplePoints.clear();
        dst.maxDist = 1.0e-6f;

        if (! snap.hasSignal || snap.validSamples <= 0)
            return;

        constexpr int N = dsp::mrUtility::analyzerFftSize;
        const int count = std::clamp (snap.validSamples, 1, N);
        const int start = N - count;

        std::array<float, polarBins> rawPeak {};
        std::array<float, polarBins> rawPower {};
        dst.samplePoints.reserve (static_cast<size_t> ((count + 1) / 2));

        float maxD = 1.0e-6f;
        const int stride = count > 2048 ? 2 : 1;
        for (int i = 0; i < count; ++i)
        {
            const size_t idx = static_cast<size_t> (start + i);
            const float l = snap.left[idx];
            const float r = snap.right[idx];
            const float m = 0.5f * (l + r);
            const float s = 0.5f * (r - l); // left-only (l>0, r=0) -> s < 0 -> LEFT
            const float dist = std::hypot (m, s);
            if (dist > maxD)
                maxD = dist;

            float ang = std::atan2 (s, m);
            if (ang > static_cast<float> (kPi * 0.5))  ang -= static_cast<float> (kPi);
            if (ang < -static_cast<float> (kPi * 0.5)) ang += static_cast<float> (kPi);
            const int bin = std::clamp (juce::roundToInt (72.0f + ang * 144.0f / static_cast<float> (kPi)), 0, polarBins - 1);
            const size_t b = static_cast<size_t> (bin);
            if (dist > rawPeak[b])
                rawPeak[b] = dist;
            rawPower[b] += dist * dist;

            if ((i % stride) == 0)
                dst.samplePoints.emplace_back (s, m);
        }
        dst.maxDist = maxD;

        auto smoothBins = [] (const std::array<float, polarBins>& src) -> std::array<float, polarBins>
        {
            std::array<float, polarBins> out {};
            for (int i = 0; i < polarBins; ++i)
            {
                const int m1 = std::max (0, i - 1);
                const int p1 = std::min (polarBins - 1, i + 1);
                const int m2 = std::max (0, i - 2);
                const int p2 = std::min (polarBins - 1, i + 2);
                out[static_cast<size_t> (i)] = 0.48f * src[static_cast<size_t> (i)]
                                             + 0.19f * (src[static_cast<size_t> (m1)] + src[static_cast<size_t> (p1)])
                                             + 0.07f * (src[static_cast<size_t> (m2)] + src[static_cast<size_t> (p2)]);
            }
            return out;
        };

        const auto smPeak = smoothBins (rawPeak);
        const auto smPow  = smoothBins (rawPower);
        float maxB = 1.0e-9f;
        float maxP = 1.0e-9f;
        for (size_t i = 0; i < static_cast<size_t> (polarBins); ++i)
        {
            if (smPeak[i] > maxB) maxB = smPeak[i];
            if (smPow[i]  > maxP) maxP = smPow[i];
        }
        for (size_t i = 0; i < static_cast<size_t> (polarBins); ++i)
        {
            dst.polarLevels[i] = smPeak[i] / maxB;
            dst.polarEnergy[i] = std::pow (smPow[i] / maxP, 0.35f);
        }

        dst.specL = computeHannSpectrum (snap.left.data(), N, snap.sampleRate);
        dst.specR = computeHannSpectrum (snap.right.data(), N, snap.sampleRate);
    }

    void MrUtilityView::pollLiveTelemetry()
    {
        if (previewOverride != nullptr || scratchSnapshot == nullptr)
            return;

        if (const auto* fx = studio.player().builtInEffect (effectId))
        {
            if (! dsp::mrUtility::readAnalyzerSnapshot (*fx, *scratchSnapshot))
                return;

            const bool nextSig = (! bypassed) && scratchSnapshot->hasSignal;
            const float nextCorr = nextSig ? scratchSnapshot->correlation : 0.0f;
            const float nextPkL = bypassed ? 0.0f : scratchSnapshot->peakL;
            const float nextPkR = bypassed ? 0.0f : scratchSnapshot->peakR;

            const bool meterChanged = (nextSig != liveHasSignal)
                || std::fabs (nextCorr - liveCorrelation) > 0.004f
                || std::fabs (nextPkL - livePeakL) > 0.001f
                || std::fabs (nextPkR - livePeakR) > 0.001f;

            liveHasSignal = nextSig;
            liveCorrelation = nextCorr;
            livePeakL = nextPkL;
            livePeakR = nextPkR;

            const bool audioAdvanced = (scratchSnapshot->sampleCounter != lastSampleCounter);
            if (audioAdvanced)
            {
                lastSampleCounter = scratchSnapshot->sampleCounter;
                if (! holdActive)
                {
                    if (bypassed)
                    {
                        liveFrame.hasSignal = false;
                    }
                    else
                    {
                        rebuildAnalyzerFrame (*scratchSnapshot, liveFrame);
                    }
                    if (vectorscopeWidget != nullptr) vectorscopeWidget->repaint();
                    if (bandWidthWidget != nullptr)   bandWidthWidget->repaint();
                }
            }

            if (meterChanged)
                repaint();
        }
        else if (liveHasSignal || livePeakL > 0.0f || livePeakR > 0.0f)
        {
            liveHasSignal = false;
            liveCorrelation = 0.0f;
            livePeakL = 0.0f;
            livePeakR = 0.0f;
            if (! holdActive)
                liveFrame.hasSignal = false;
            repaint();
            if (vectorscopeWidget != nullptr) vectorscopeWidget->repaint();
            if (bandWidthWidget != nullptr)   bandWidthWidget->repaint();
        }
    }

    // =========================================================================
    // Model Sync, Automation, Timer & Lifecycle
    // =========================================================================
    void MrUtilityView::projectChanged()
    {
        refresh();
    }

    void MrUtilityView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        bypassed = e->bypassed;
        if (chrome != nullptr)
            chrome->refreshFromModel();

        const auto& specs = dsp::mrUtility::specs();
        for (size_t i = 0; i < specs.size() && i < cachedParams.size(); ++i)
        {
            const auto it = e->params.find (specs[i].id);
            cachedParams[i] = it != e->params.end()
                ? std::clamp (it->second, specs[i].min, specs[i].max)
                : specs[i].defaultValue;
        }

        const bool monoOn = paramValue (dsp::mrUtility::monoIndex) >= 0.5f;
        const bool stereoOn = paramValue (dsp::mrUtility::stereoizeIndex) >= 0.5f;
        const bool bandOn = paramValue (dsp::mrUtility::bandModeIndex) >= 0.5f;

        for (int i = 0; i < 3; ++i)
            scopeModeBtns[static_cast<size_t> (i)]->setActive (i == currentScopeMode);
        if (holdBtn != nullptr)
        {
            holdBtn->setButtonText (holdActive ? "Held" : "Hold");
            holdBtn->setActive (holdActive);
        }

        if (bandMasterSwitch != nullptr)
            bandMasterSwitch->setToggleState (bandOn, juce::dontSendNotification);
        if (stereoizeSwitch != nullptr)
            stereoizeSwitch->setToggleState (stereoOn, juce::dontSendNotification);

        for (int slot = 0; slot < 5; ++slot)
        {
            const int pIdx = kDialParamIndices[static_cast<size_t> (slot)];
            const float val = paramValue (pIdx);
            const bool active = (! bypassed)
                             && (slot < 3 || stereoOn)
                             && ! (monoOn && pIdx == dsp::mrUtility::widthIndex);

            auto& dial = dials[static_cast<size_t> (slot)];
            dial.getProperties().set ("utilEnabled", active);
            if (! dial.isMouseButtonDown())
                dial.setValue (val, juce::dontSendNotification);
            dial.repaint();

            if (dialReadouts[static_cast<size_t> (slot)] != nullptr)
                dialReadouts[static_cast<size_t> (slot)]->setDisplay (formatParamValue (pIdx, val), active);
        }

        for (int i = 0; i < 4; ++i)
            phaseBtns[static_cast<size_t> (i)]->setToggleState (
                paramValue (dsp::mrUtility::invertLIndex + i) >= 0.5f, juce::dontSendNotification);

        if (deleteBtn != nullptr && chrome != nullptr)
            deleteBtn->setEnabled (chrome->activeUserPresetFile().existsAsFile());
        if (undoBtn != nullptr)
            undoBtn->setEnabled (studio.canUndo());
        if (redoBtn != nullptr)
            redoBtn->setEnabled (studio.canRedo());

        if (vectorscopeWidget != nullptr) vectorscopeWidget->repaint();
        if (bandWidthWidget != nullptr)   bandWidthWidget->repaint();
        repaint();
    }

    void MrUtilityView::syncAutomationNow()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();
        const int ch = channel();
        if (ch < 0)
            return;

        const auto& specs = dsp::mrUtility::specs();
        bool anyChanged = false;
        for (int slot = 0; slot < 5; ++slot)
        {
            const int pIdx = kDialParamIndices[static_cast<size_t> (slot)];
            auto& dial = dials[static_cast<size_t> (slot)];
            if (dial.isMouseButtonDown())
                continue;
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId,
                                                      specs[static_cast<size_t> (pIdx)].id))
            {
                if (std::fabs (*v - cachedParams[static_cast<size_t> (pIdx)]) > 1.0e-5f)
                {
                    cachedParams[static_cast<size_t> (pIdx)] = *v;
                    dial.setValue (*v, juce::dontSendNotification);
                    if (dialReadouts[static_cast<size_t> (slot)] != nullptr)
                    {
                        const bool active = static_cast<bool> (dial.getProperties().getWithDefault ("utilEnabled", true));
                        dialReadouts[static_cast<size_t> (slot)]->setDisplay (formatParamValue (pIdx, *v), active);
                    }
                    anyChanged = true;
                }
            }
        }
        for (int pIdx = dsp::mrUtility::band1WidthIndex; pIdx <= dsp::mrUtility::split3Index; ++pIdx)
        {
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId,
                                                      specs[static_cast<size_t> (pIdx)].id))
            {
                if (std::fabs (*v - cachedParams[static_cast<size_t> (pIdx)]) > 1.0e-5f)
                {
                    cachedParams[static_cast<size_t> (pIdx)] = *v;
                    anyChanged = true;
                }
            }
        }
        if (anyChanged && bandWidthWidget != nullptr)
            bandWidthWidget->repaint();
    }

    void MrUtilityView::stepTimerForTest()
    {
        timerCallback();
    }

    void MrUtilityView::timerCallback()
    {
        syncAutomationNow();
        pollLiveTelemetry();
    }

    void MrUtilityView::updateTimerCadence()
    {
        if (! isVisible())
        {
            stopTimer();
            return;
        }
        // Reduced motion uses stepped 4 Hz (250 ms); normal updates at 25 Hz (40 ms).
        startTimer (reducedMotion ? 250 : 40);
    }

    void MrUtilityView::visibilityChanged()
    {
        updateTimerCadence();
    }

    void MrUtilityView::lookAndFeelChanged()
    {
        if (knobLnf != nullptr)
            knobLnf->invalidateAll();
        repaint();
        if (vectorscopeWidget != nullptr) vectorscopeWidget->repaint();
        if (bandWidthWidget != nullptr)   bandWidthWidget->repaint();
        if (helpOverlay != nullptr)       helpOverlay->repaint();
        if (presetOverlay != nullptr)     presetOverlay->repaint();
    }

    void MrUtilityView::mouseDown (const juce::MouseEvent& e)
    {
        dismissFloatingEditor();
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrUtilityView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::F1Key)
        {
            setHelpOpen (! isHelpOpen());
            return true;
        }
        if (k == juce::KeyPress::escapeKey)
        {
            if (isHelpOpen())
            {
                setHelpOpen (false);
                return true;
            }
            if (isSavePresetOverlayOpen())
            {
                presetOverlay->setVisible (false);
                repaint();
                return true;
            }
        }
        if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'z' || k.getKeyCode() == 'Z'))
        {
            if (k.getModifiers().isShiftDown())
            {
                if (studio.canRedo())
                    studio.redo();
            }
            else if (studio.canUndo())
            {
                studio.undo();
            }
            return true;
        }
        return false;
    }

    // =========================================================================
    // Painting & Resizing (Single Geometry Calculation via LayoutTransform)
    // =========================================================================
    void MrUtilityView::paint (juce::Graphics& g)
    {
        const auto bounds = getLocalBounds();
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, bounds, cs, true);

        const auto lt = computeLayout (bounds);
        const float s = lt.s;
        const auto hair = cardHairline();
        const auto plotCol = plotSurface();

        // 1. Upper cards: Vectorscope (12, 69, 428x283) & Band Width (452, 69, 496x283)
        paintPanelCard (g, lt.rectF (12.0f, 69.0f, 428.0f, 283.0f), s);
        paintPanelCard (g, lt.rectF (452.0f, 69.0f, 496.0f, 283.0f), s);

        // Vectorscope Correlation Bar (y=314..345)
        {
            const auto corrCol = correlationColour (liveCorrelation, liveHasSignal);
            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.4f * s, 8.0f, 21.0f), Weight::semibold));
            g.drawText ("Correlation", lt.rectI (26.0f, 316.0f, 82.0f, 20.0f), juce::Justification::centredLeft, true);

            g.setColour (corrCol);
            g.setFont (monoFont (std::clamp (14.0f * s, 8.5f, 23.0f)));
            g.drawText (formatCorrelation (liveCorrelation, liveHasSignal),
                        lt.rectI (104.0f, 315.0f, 58.0f, 22.0f), juce::Justification::centredRight, true);

            const auto track = lt.rectF (181.0f, 317.0f, 244.0f, 7.0f);
            const float tRad = std::clamp (3.0f * s, 1.5f, 5.0f);
            g.setColour (plotCol);
            g.fillRoundedRectangle (track, tRad);
            g.setColour (hair);
            g.drawRoundedRectangle (track.reduced (0.5f), tRad, 1.0f);

            const float midX = lt.px (303.0f);
            if (liveHasSignal)
            {
                const float c = std::clamp (liveCorrelation, -1.0f, 1.0f);
                const float barW = std::abs (c) * 122.0f * lt.sx;
                const float bx = c >= 0.0f ? midX : (midX - barW);
                g.setColour (corrCol);
                g.fillRoundedRectangle (bx, track.getY(), std::max (2.0f, barW), track.getHeight(), tRad);
            }

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (10.3f * s, 6.8f, 17.0f), Weight::semibold));
            for (int k : { -1, 0, 1 })
            {
                const float tx = lt.px (303.0f + static_cast<float> (k) * 119.0f);
                g.drawLine (tx, lt.py (314.0f), tx, lt.py (327.0f), 1.0f);
                const char* lbl = (k == 1) ? "+1" : (k == 0 ? "0" : "-1");
                g.drawText (lbl, juce::Rectangle<float> (tx - 14.0f * s, lt.py (331.0f), 28.0f * s, 15.0f * lt.sy),
                            juce::Justification::centred, false);
            }
        }

        // Band Width card header text
        {
            g.setColour (colour::text);
            g.setFont (font (std::clamp (10.7f * s, 7.2f, 18.0f), Weight::semibold));
            g.drawText ("BAND WIDTH", lt.rectI (467.0f, 84.0f, 96.0f, 20.0f), juce::Justification::centredLeft, true);

            const bool bandOn = paramValue (dsp::mrUtility::bandModeIndex) >= 0.5f;
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.6f * s, 7.5f, 19.0f), Weight::medium));
            g.drawText (bandOn ? "4 bands" : "Bypassed", lt.rectI (614.0f, 84.0f, 96.0f, 20.0f), juce::Justification::centredLeft, true);
        }

        // 2. Lower cards: Master (12, 363, 428x175), Stereoize (452, 363, 192x175), Phase & Channel (656, 363, 292x175)
        struct LowerCardSpec { float x, w; const char* title; };
        for (const auto& lc : std::array<LowerCardSpec, 3> {
                 { { 12.0f, 428.0f, "MASTER" }, { 452.0f, 192.0f, "STEREOIZE" }, { 656.0f, 292.0f, "PHASE & CHANNEL" } } })
        {
            paintPanelCard (g, lt.rectF (lc.x, 363.0f, lc.w, 175.0f), s);
            g.setColour (colour::text);
            g.setFont (font (std::clamp (10.7f * s, 7.2f, 18.0f), Weight::semibold));
            g.drawText (lc.title, lt.rectI (lc.x + 14.0f, 372.0f, lc.w - 30.0f, 20.0f), juce::Justification::centredLeft, true);
            g.setColour (hair);
            g.drawLine (lt.px (lc.x + 12.0f), lt.py (397.0f), lt.px (lc.x + lc.w - 12.0f), lt.py (397.0f), 1.0f);
        }

        // Master status tag (right of MASTER heading)
        {
            const bool monoOn = paramValue (dsp::mrUtility::monoIndex) >= 0.5f;
            const bool widthZero = paramValue (dsp::mrUtility::widthIndex) <= 1.0e-5f;
            const juce::String st = monoOn ? "Mono fold" : (widthZero ? "Width at zero" : "Stereo");
            g.setColour (monoOn ? colour::band6 : colour::textDim);
            g.setFont (font (std::clamp (11.5f * s, 7.5f, 19.0f), Weight::medium));
            g.drawText (st, lt.rectI (295.0f, 372.0f, 130.0f, 20.0f), juce::Justification::centredRight, true);
        }

        // Dial Labels above each of the 5 rotary knobs
        {
            const bool monoOn = paramValue (dsp::mrUtility::monoIndex) >= 0.5f;
            const bool stereoOn = paramValue (dsp::mrUtility::stereoizeIndex) >= 0.5f;
            const float lblFont = std::clamp (12.6f * s, 8.0f, 21.0f);
            g.setFont (font (lblFont, Weight::semibold));
            for (int slot = 0; slot < 5; ++slot)
            {
                const int pIdx = kDialParamIndices[static_cast<size_t> (slot)];
                const bool active = (! bypassed) && (slot < 3 || stereoOn) && ! (monoOn && pIdx == dsp::mrUtility::widthIndex);
                g.setColour (active ? colour::text : colour::text.interpolatedWith (colour::textDim, 0.60f));
                const float cx = kDialCenterX[static_cast<size_t> (slot)];
                g.drawText (kDialLabels[static_cast<size_t> (slot)],
                            lt.rectI (cx - 46.0f, 403.0f, 92.0f, 18.0f), juce::Justification::centred, true);
            }
        }

        // Post-balance sample-peak meters (L at y=498, R at y=518)
        for (int chIdx = 0; chIdx < 2; ++chIdx)
        {
            const float y = 498.0f + static_cast<float> (chIdx) * 20.0f;
            const float pk = (chIdx == 0) ? livePeakL : livePeakR;
            const double db = (std::isfinite (pk) && pk > 1.0e-5f) ? (20.0 * std::log10 (static_cast<double> (pk))) : -120.0;
            const float norm = static_cast<float> (std::clamp ((db + 60.0) / 60.0, 0.0, 1.0));

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.4f * s, 7.5f, 18.0f), Weight::semibold));
            g.drawText (chIdx == 0 ? "L" : "R", lt.rectI (667.0f, y - 8.0f, 18.0f, 16.0f), juce::Justification::centredLeft, false);

            const auto track = lt.rectF (688.0f, y - 3.0f, 171.0f, 6.0f);
            const float mRad = std::clamp (2.5f * s, 1.2f, 4.0f);
            g.setColour (plotCol);
            g.fillRoundedRectangle (track, mRad);
            g.setColour (hair);
            g.drawRoundedRectangle (track.reduced (0.5f), mRad, 1.0f);

            if (norm > 0.001f)
            {
                const auto fillCol = db >= 0.0 ? colour::danger : (chIdx == 0 ? colour::band3 : colour::band5);
                g.setColour (fillCol);
                g.fillRoundedRectangle (track.getX(), track.getY(), track.getWidth() * norm, track.getHeight(), mRad);
            }

            // 12 segment dividers matching SVG
            g.setColour (colour::raised);
            for (int seg = 1; seg < 12; ++seg)
            {
                const float sxPos = track.getX() + track.getWidth() * (static_cast<float> (seg) / 12.0f);
                g.drawLine (sxPos, track.getY(), sxPos, track.getBottom(), 1.0f);
            }

            g.setColour (db >= 0.0 ? colour::danger : colour::text);
            g.setFont (monoFont (std::clamp (11.5f * s, 7.2f, 19.0f)));
            g.drawText (formatPeakDb (pk), lt.rectI (862.0f, y - 9.0f, 72.0f, 18.0f), juce::Justification::centredRight, true);
        }

        // 3. Footer divider, Channel label, and live Phase Status + Dot
        {
            g.setColour (hair);
            g.drawLine (lt.px (309.0f), lt.py (556.0f), lt.px (309.0f), lt.py (576.0f), 1.0f);

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.0f * s, 7.5f, 20.0f), Weight::semibold));
            g.drawText (channelDisplayLabel(), lt.rectI (392.0f, 556.0f, 172.0f, 20.0f), juce::Justification::centredLeft, true);

            const auto stCol = phaseStatusColour();
            g.setColour (stCol);
            g.setFont (font (std::clamp (12.0f * s, 7.5f, 20.0f), Weight::semibold));
            g.drawText (phaseStatusText(), lt.rectI (646.0f, 556.0f, 134.0f, 20.0f), juce::Justification::centredRight, true);

            const float dotR = std::max (2.2f, 3.2f * s);
            const float dotX = lt.px (790.0f);
            const float dotY = lt.py (566.0f);
            g.fillEllipse (dotX - dotR, dotY - dotR, dotR * 2.0f, dotR * 2.0f);
        }
    }

    void MrUtilityView::resized()
    {
        const auto bounds = getLocalBounds();
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (bounds, cs);

        const auto lt = computeLayout (bounds);

        // Vectorscope mode buttons + Hold + Plot
        scopeModeBtns[0]->setBounds (lt.rectI (24.0f,  80.0f, 106.0f, 26.0f));
        scopeModeBtns[1]->setBounds (lt.rectI (136.0f, 80.0f,  98.0f, 26.0f));
        scopeModeBtns[2]->setBounds (lt.rectI (240.0f, 80.0f,  88.0f, 26.0f));
        holdBtn->setBounds          (lt.rectI (365.0f, 80.0f,  62.0f, 26.0f));
        vectorscopeWidget->setBounds (lt.rectI (24.0f, 115.0f, 403.0f, 185.0f));

        // Band Width controls + Analyzer plot
        bandMasterSwitch->setBounds (lt.rectI (566.0f, 85.0f,  35.0f, 18.0f));
        resetBandsBtn->setBounds    (lt.rectI (819.0f, 80.0f, 119.0f, 26.0f));
        bandWidthWidget->setBounds  (lt.rectI (464.0f, 114.0f, 472.0f, 227.0f));

        // 5 Lower rotary dials + clickable readouts
        for (int slot = 0; slot < 5; ++slot)
        {
            const float cx = kDialCenterX[static_cast<size_t> (slot)];
            const float r = kDialRadius[static_cast<size_t> (slot)];
            const float rw = kDialReadW[static_cast<size_t> (slot)];
            const float span = r + 10.0f;
            dials[static_cast<size_t> (slot)].setBounds (lt.rectI (cx - span, 459.0f - span, span * 2.0f, span * 2.0f));
            dialReadouts[static_cast<size_t> (slot)]->setBounds (lt.rectI (cx - rw * 0.5f, 503.0f, rw, 20.0f));
        }

        stereoizeSwitch->setBounds (lt.rectI (596.0f, 372.0f, 35.0f, 18.0f));

        // Phase & Channel 2x2 grid
        phaseBtns[0]->setBounds (lt.rectI (665.0f, 407.0f, 130.0f, 33.0f));
        phaseBtns[1]->setBounds (lt.rectI (804.0f, 407.0f, 130.0f, 33.0f));
        phaseBtns[2]->setBounds (lt.rectI (665.0f, 449.0f, 130.0f, 33.0f));
        phaseBtns[3]->setBounds (lt.rectI (804.0f, 449.0f, 130.0f, 33.0f));

        // Footer buttons
        initBtn->setBounds   (lt.rectI (136.0f, 553.0f, 40.0f, 26.0f));
        saveBtn->setBounds   (lt.rectI (182.0f, 553.0f, 60.0f, 26.0f));
        deleteBtn->setBounds (lt.rectI (246.0f, 553.0f, 56.0f, 26.0f));
        helpBtn->setBounds   (lt.rectI (316.0f, 553.0f, 64.0f, 26.0f));
        undoBtn->setBounds   (lt.rectI (574.0f, 553.0f, 32.0f, 26.0f));
        redoBtn->setBounds   (lt.rectI (610.0f, 553.0f, 32.0f, 26.0f));

        // Overlays constrained strictly within owner bounds (even at 50% zoom!)
        if (helpOverlay != nullptr)
        {
            const auto inner = bounds.reduced (std::max (10, juce::roundToInt (36.0f * lt.sx)),
                                               std::max (10, juce::roundToInt (32.0f * lt.sy)));
            helpOverlay->setBounds (inner);
        }
        if (presetOverlay != nullptr)
        {
            const int pw = std::min (bounds.getWidth() - 20, std::max (280, juce::roundToInt (380.0f * lt.s)));
            const int ph = std::min (bounds.getHeight() - 20, std::max (150, juce::roundToInt (172.0f * lt.s)));
            presetOverlay->setBounds (bounds.withSizeKeepingCentre (pw, ph));
        }
    }
}
