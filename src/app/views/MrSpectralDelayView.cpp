#include "MrSpectralDelayView.h"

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
    namespace sd = dsp::spectralDelay;

    namespace
    {
        constexpr double kPi = std::numbers::pi;
        constexpr double kTau = 2.0 * std::numbers::pi;

        // Logical display geometry on the 960 x 680 reference artboard
        constexpr float kEchoLeft = 40.0f;
        constexpr float kEchoWidth = 304.0f;
        constexpr float kEchoMidY = 192.0f;
        constexpr float kEchoTop = 148.0f;
        constexpr float kEchoBottom = 259.0f;

        constexpr float kSpecLeft = 406.0f;
        constexpr float kSpecTop = 122.0f;
        constexpr float kSpecWidth = 489.0f;
        constexpr float kSpecHeight = 144.0f;
        constexpr float kSpecRight = kSpecLeft + kSpecWidth;
        constexpr float kSpecBottom = kSpecTop + kSpecHeight;

        constexpr double kMinAxisHz = 20.0;
        constexpr double kMaxAxisHz = 20000.0;
        constexpr double kMinCrossoverGapHz = 120.0;

        constexpr std::array<const char*, sd::numParams> kParamIds {{
            "lowMidHz", "midHighHz", "sync",
            "lowMs", "lowSync", "lowFb", "lowGain",
            "midMs", "midSync", "midFb", "midGain",
            "highMs", "highSync", "highFb", "highGain",
            "glideMs", "mix", "tailPolicy", "outputGainDb"
        }};

        constexpr std::array<const char*, sd::numRegions> kBandNames {{ "Low", "Mid", "High" }};

        struct KnobSlotSpec
        {
            int band;          // 0..2 for band cards, -1 for bottom panel
            int freeParam;     // param index when sync off (or always)
            int syncParam;     // param index when sync on (same as freeParam if not time)
            float cx;
            float cy;
            float faceRadius;  // 20 (40px), 28 (56px), 25 (50px), 45 (90px)
            float readoutW;
            float readoutY;
            float readoutH;
            bool isMaster;
            bool isBandGain;
            bool isBottomSide;
        };

        constexpr std::array<KnobSlotSpec, MrSpectralDelayView::numVisibleKnobs> kKnobSlots {{
            // Low Band card (left = 12)
            { 0, sd::pLowMs,        sd::pLowSync,      60.0f, 386.0f, 20.0f,  82.0f, 432.0f, 21.0f, false, false, false },
            { 0, sd::pLowFb,        sd::pLowFb,       157.0f, 386.0f, 20.0f,  82.0f, 432.0f, 21.0f, false, false, false },
            { 0, sd::pLowGain,      sd::pLowGain,     263.0f, 386.0f, 28.0f,  82.0f, 432.0f, 21.0f, false, true,  false },
            // Mid Band card (left = 327)
            { 1, sd::pMidMs,        sd::pMidSync,     375.0f, 386.0f, 20.0f,  82.0f, 432.0f, 21.0f, false, false, false },
            { 1, sd::pMidFb,        sd::pMidFb,       472.0f, 386.0f, 20.0f,  82.0f, 432.0f, 21.0f, false, false, false },
            { 1, sd::pMidGain,      sd::pMidGain,     578.0f, 386.0f, 28.0f,  82.0f, 432.0f, 21.0f, false, true,  false },
            // High Band card (left = 642)
            { 2, sd::pHighMs,       sd::pHighSync,    690.0f, 386.0f, 20.0f,  82.0f, 432.0f, 21.0f, false, false, false },
            { 2, sd::pHighFb,       sd::pHighFb,      787.0f, 386.0f, 20.0f,  82.0f, 432.0f, 21.0f, false, false, false },
            { 2, sd::pHighGain,     sd::pHighGain,    893.0f, 386.0f, 28.0f,  82.0f, 432.0f, 21.0f, false, true,  false },
            // Bottom panel: Crossovers | Overall Gain (x = 480) | Global
            { -1, sd::pLowMidHz,     sd::pLowMidHz,    100.0f, 550.0f, 25.0f,  94.0f, 592.0f, 24.0f, false, false, true  },
            { -1, sd::pMidHighHz,    sd::pMidHighHz,   258.0f, 550.0f, 25.0f,  94.0f, 592.0f, 24.0f, false, false, true  },
            { -1, sd::pOutputGainDb, sd::pOutputGainDb, 480.0f, 539.0f, 45.0f, 104.0f, 593.0f, 28.0f, true,  false, false },
            { -1, sd::pGlideMs,      sd::pGlideMs,     702.0f, 550.0f, 25.0f,  94.0f, 592.0f, 24.0f, false, false, true  },
            { -1, sd::pMix,          sd::pMix,         860.0f, 550.0f, 25.0f,  94.0f, 592.0f, 24.0f, false, false, true  }
        }};

        // Drawer order covering all 19 parameters logically
        constexpr std::array<int, sd::numParams> kDrawerOrder {{
            sd::pOutputGainDb, sd::pMix, sd::pGlideMs, sd::pSync, sd::pTailPolicy,
            sd::pLowMidHz, sd::pMidHighHz,
            sd::pLowMs, sd::pLowSync, sd::pLowFb, sd::pLowGain,
            sd::pMidMs, sd::pMidSync, sd::pMidFb, sd::pMidGain,
            sd::pHighMs, sd::pHighSync, sd::pHighFb, sd::pHighGain
        }};

        [[nodiscard]] juce::String utf8Minus() { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8Middot() { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8EnDash() { return juce::String::fromUTF8 ("\xE2\x80\x93"); }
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
            for (int step = 1; step <= 14; ++step)
            {
                const float amt = static_cast<float> (step) * 0.07f;
                candidate = bgIsDark ? fg.brighter (amt) : fg.darker (amt);
                if (contrastRatio (candidate, bg) >= minRatio)
                    return candidate;
            }
            return bgIsDark ? colour::pianoWhite : colour::onContent;
        }

        [[nodiscard]] std::array<float, sd::numParams> defaultParamArray() noexcept
        {
            std::array<float, sd::numParams> out {};
            const auto& sp = sd::specs();
            for (size_t i = 0; i < out.size() && i < sp.size(); ++i)
                out[i] = sp[i].defaultValue;
            return out;
        }

        [[nodiscard]] bool isChoiceParam (int paramIndex) noexcept
        {
            const auto& sp = sd::specs();
            if (paramIndex < 0 || paramIndex >= static_cast<int> (sp.size()))
                return false;
            return sp[static_cast<size_t> (paramIndex)].choices != nullptr;
        }

        [[nodiscard]] bool isDbParam (int paramIndex) noexcept
        {
            return paramIndex == sd::pLowGain || paramIndex == sd::pMidGain
                || paramIndex == sd::pHighGain || paramIndex == sd::pOutputGainDb;
        }

        [[nodiscard]] bool isFreqParam (int paramIndex) noexcept
        {
            return paramIndex == sd::pLowMidHz || paramIndex == sd::pMidHighHz;
        }

        [[nodiscard]] double dbToLinearVis (double db) noexcept
        {
            return std::pow (10.0, db / 20.0);
        }

        [[nodiscard]] double bandGainLinear (double db) noexcept
        {
            return db <= -23.9 ? 0.0 : std::pow (10.0, std::clamp (db, -24.0, 12.0) / 20.0);
        }

        [[nodiscard]] float linearToDbfs (float lin) noexcept
        {
            return 20.0f * std::log10 (std::max (lin, 1.0e-7f));
        }

        [[nodiscard]] float angleDegForParam (int paramIndex, double value) noexcept
        {
            const auto& sp = sd::specs()[static_cast<size_t> (std::clamp (paramIndex, 0, sd::numParams - 1))];
            const double lo = static_cast<double> (sp.min);
            const double hi = static_cast<double> (sp.max);
            const double z = std::clamp (value, lo, hi);
            if (lo < 0.0)
            {
                // Keep 0 dB (unity) aligned at 12 o'clock (0 deg) even for asymmetric -24..+12 dB ranges
                return static_cast<float> (z < 0.0 ? (135.0 * z / (-lo)) : (135.0 * z / hi));
            }
            if (sp.logarithmic && lo > 0.0)
            {
                const double t = std::log (z / lo) / std::log (hi / lo);
                return static_cast<float> (-135.0 + 270.0 * t);
            }
            const double t = (z - lo) / std::max (1.0e-9, hi - lo);
            return static_cast<float> (-135.0 + 270.0 * t);
        }

        [[nodiscard]] juce::Point<float> polarPoint (float cx, float cy, float r, float degFromTop) noexcept
        {
            const float rad = degFromTop * static_cast<float> (kPi / 180.0);
            return { cx + r * std::sin (rad), cy - r * std::cos (rad) };
        }

        [[nodiscard]] bool paramsMatchArray (const std::array<float, sd::numParams>& a,
                                             const std::array<float, sd::numParams>& b,
                                             bool ignoreOutputGain = false) noexcept
        {
            for (size_t i = 0; i < a.size(); ++i)
            {
                if (ignoreOutputGain && static_cast<int> (i) == sd::pOutputGainDb)
                    continue;
                if (std::abs (a[i] - b[i]) > 1.0e-3f)
                    return false;
            }
            return true;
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

        [[nodiscard]] double bandDelayMs (const std::array<float, sd::numParams>& params, int band, double bpm) noexcept
        {
            const bool syncOn = params[sd::pSync] >= 0.5f;
            const int base = sd::pLowMs + 4 * std::clamp (band, 0, sd::numRegions - 1);
            return sd::regionDelayMs (syncOn, params[static_cast<size_t> (base)],
                                      static_cast<int> (std::lround (params[static_cast<size_t> (base + 1)])), bpm);
        }
    }

    // =========================================================================
    // Static scale persistence & pure math/formatting/FFT helpers
    // =========================================================================
    float MrSpectralDelayView::loadDefaultScale()
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        const auto saved = settings.getDoubleValue (setup::key::mrSpectralDelayDefaultScale, defaultScale);
        return clampScale (static_cast<float> (saved));
    }

    void MrSpectralDelayView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        settings.setValue (setup::key::mrSpectralDelayDefaultScale, static_cast<double> (clampScale (scale)));
        settings.saveIfNeeded();
    }

    void MrSpectralDelayView::resetDefaultScale()
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        settings.removeValue (setup::key::mrSpectralDelayDefaultScale);
        settings.saveIfNeeded();
    }

    float MrSpectralDelayView::freqToLogicalX (double freqHz) noexcept
    {
        const double f = std::clamp (freqHz, kMinAxisHz, kMaxAxisHz);
        return static_cast<float> (static_cast<double> (kSpecLeft)
                                   + std::log10 (f / kMinAxisHz) * static_cast<double> (kSpecWidth) / 3.0);
    }

    double MrSpectralDelayView::logicalXToFreq (float logicalX) noexcept
    {
        const double t = std::clamp ((static_cast<double> (logicalX) - static_cast<double> (kSpecLeft))
                                         / static_cast<double> (kSpecWidth),
                                     0.0, 1.0);
        return kMinAxisHz * std::pow (10.0, 3.0 * t);
    }

    float MrSpectralDelayView::gainDbToLogicalY (double gainDb) noexcept
    {
        const double g = std::clamp (gainDb, -24.0, 12.0);
        return static_cast<float> (static_cast<double> (kSpecTop) + (12.0 - g) * static_cast<double> (kSpecHeight) / 36.0);
    }

    double MrSpectralDelayView::logicalYToGainDb (float logicalY) noexcept
    {
        const double t = std::clamp ((static_cast<double> (logicalY) - static_cast<double> (kSpecTop))
                                         / static_cast<double> (kSpecHeight),
                                     0.0, 1.0);
        return std::clamp (12.0 - t * 36.0, -24.0, 12.0);
    }

    float MrSpectralDelayView::bandHandleLogicalX (int band, double lowMidHz, double midHighHz) noexcept
    {
        const double f1 = std::clamp (lowMidHz, 60.0, 1200.0);
        const double f2 = std::clamp (midHighHz, std::max (f1 + kMinCrossoverGapHz, 1000.0), 12000.0);
        double centerHz = 1000.0;
        if (band == 0)
            centerHz = std::sqrt (kMinAxisHz * f1);
        else if (band == 1)
            centerHz = std::sqrt (f1 * f2);
        else
            centerHz = std::sqrt (f2 * kMaxAxisHz);
        return freqToLogicalX (centerHz);
    }

    double MrSpectralDelayView::computeEchoSpanMs (const std::array<float, numParams>& params, double bpm) noexcept
    {
        double maxMs = 1.0;
        for (int k = 0; k < numBands; ++k)
            maxMs = std::max (maxMs, bandDelayMs (params, k, bpm));
        const double raw = std::ceil ((maxMs * 3.3) / 250.0) * 250.0;
        return std::max (250.0, raw);
    }

    std::vector<MrSpectralDelayView::EchoTap> MrSpectralDelayView::computePredictedEchoes (const std::array<float, numParams>& params,
                                                                                           double bpm)
    {
        const double span = computeEchoSpanMs (params, bpm);
        std::vector<EchoTap> taps;
        taps.reserve (48);

        for (int k = 0; k < numBands; ++k)
        {
            const double ms = bandDelayMs (params, k, bpm);
            const double gDb = static_cast<double> (params[static_cast<size_t> (sd::pLowGain + 4 * k)]);
            const double gainLin = bandGainLinear (gDb);
            if (gainLin <= 0.0)
                continue;
            const double fb = std::clamp (static_cast<double> (params[static_cast<size_t> (sd::pLowFb + 4 * k)]) * 0.01, 0.0, 0.90);
            const int maxRepeats = std::min (100, static_cast<int> (std::floor (span / std::max (1.0, ms))));
            double p = gainLin;
            for (int j = 1; j <= maxRepeats; ++j)
            {
                if (p < 0.0025)
                    break;
                EchoTap tap;
                tap.band = k;
                tap.repeat = j;
                tap.timeMs = ms * static_cast<double> (j);
                tap.amp = p;
                tap.logicalX = static_cast<float> (static_cast<double> (kEchoLeft) + static_cast<double> (kEchoWidth) * tap.timeMs / span);
                taps.push_back (tap);
                p *= fb;
            }
        }

        std::stable_sort (taps.begin(), taps.end(), [] (const EchoTap& a, const EchoTap& b) noexcept
        {
            return a.logicalX < b.logicalX;
        });
        return taps;
    }

    double MrSpectralDelayView::computeWetGainEnvelopeDb (double freqHz,
                                                          const std::array<float, numParams>& params,
                                                          double sampleRate) noexcept
    {
        const auto w = sd::crossoverWeights (freqHz, params[sd::pLowMidHz], params[sd::pMidHighHz], sampleRate);
        const double sum = w[0] * bandGainLinear (params[sd::pLowGain])
                         + w[1] * bandGainLinear (params[sd::pMidGain])
                         + w[2] * bandGainLinear (params[sd::pHighGain]);
        return 20.0 * std::log10 (std::max (sum, 1.0e-6));
    }

    double MrSpectralDelayView::snapParamValue (int paramIndex, double value) noexcept
    {
        const auto& sp = sd::specs()[static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1))];
        const double clamped = std::clamp (value, static_cast<double> (sp.min), static_cast<double> (sp.max));
        if (sp.toggle || sp.choices != nullptr)
            return std::round (clamped);
        if (isDbParam (paramIndex))
            return std::round (clamped * 10.0) / 10.0;
        return std::round (clamped);
    }

    juce::String MrSpectralDelayView::formatFrequency (double hz)
    {
        if (hz >= 1000.0)
        {
            const double khz = std::round (hz) / 1000.0;
            // Compact kHz display matching reference (e.g. "2.5 kHz", "2.25 kHz", "10 kHz")
            juce::String s (khz, 3);
            while (s.containsChar ('.') && (s.endsWithChar ('0') || s.endsWithChar ('.')))
            {
                const bool wasDot = s.endsWithChar ('.');
                s = s.dropLastCharacters (1);
                if (wasDot)
                    break;
            }
            return s + " kHz";
        }
        return juce::String (juce::roundToInt (hz)) + " Hz";
    }

    juce::String MrSpectralDelayView::formatSignedDb (double db)
    {
        if (! std::isfinite (db) || db < -95.0)
            return utf8Minus() + utf8Infinity() + " dB";
        const double rounded = std::round (db * 10.0) / 10.0;
        if (rounded > 0.049)
            return "+" + juce::String (rounded, 1) + " dB";
        if (rounded < -0.049)
            return "-" + juce::String (std::abs (rounded), 1) + " dB";
        return "0.0 dB";
    }

    juce::String MrSpectralDelayView::formatPeakDb (float db)
    {
        if (! std::isfinite (db) || db < -95.0f)
            return utf8Minus() + utf8Infinity() + " dB";
        return juce::String (static_cast<double> (db), 1) + " dB";
    }

    juce::String MrSpectralDelayView::formatParamValue (int paramIndex, double value)
    {
        const auto& sp = sd::specs()[static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1))];
        if (sp.toggle)
            return value >= 0.5 ? "On" : "Off";
        if (sp.choices != nullptr)
            return juce::String (dsp::choiceName (sp, static_cast<float> (std::lround (value))));
        if (isDbParam (paramIndex))
            return formatSignedDb (value);
        if (isFreqParam (paramIndex))
            return formatFrequency (value);
        if (std::strcmp (sp.unit, "%") == 0)
            return juce::String (juce::roundToInt (value)) + "%";
        return juce::String (juce::roundToInt (value)) + " ms";
    }

    std::optional<double> MrSpectralDelayView::parseParamText (int paramIndex, const juce::String& text)
    {
        const auto& sp = sd::specs()[static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1))];
        juce::String cleaned = text.trim();
        if (cleaned.isEmpty())
            return std::nullopt;
        cleaned = cleaned.replace (utf8Minus(), "-").replace (",", ".");

        if (sp.toggle)
        {
            const auto low = cleaned.toLowerCase();
            if (low == "on" || low == "true" || low == "1" || low == "yes")
                return 1.0;
            if (low == "off" || low == "false" || low == "0" || low == "no")
                return 0.0;
            return std::nullopt;
        }

        if (sp.choices != nullptr)
        {
            const int count = dsp::choiceCount (sp);
            const auto low = cleaned.toLowerCase();
            for (int i = 0; i < count; ++i)
            {
                const juce::String name = juce::String (dsp::choiceName (sp, static_cast<float> (i))).toLowerCase();
                if (low == name || low.removeCharacters (" ") == name.removeCharacters (" "))
                    return static_cast<double> (i);
            }
            if (cleaned.containsOnly ("0123456789"))
            {
                const int idx = cleaned.getIntValue();
                if (idx >= 0 && idx < count)
                    return static_cast<double> (idx);
            }
            return std::nullopt;
        }

        const bool hasK = cleaned.containsIgnoreCase ("k");
        const bool hasS = cleaned.endsWithIgnoreCase ("s") && ! cleaned.endsWithIgnoreCase ("ms");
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

        if (isFreqParam (paramIndex) && hasK)
            val *= 1000.0;
        else if (paramIndex == sd::pMidHighHz && val > 0.0 && val <= 20.0)
            val *= 1000.0;
        else if ((paramIndex == sd::pLowMs || paramIndex == sd::pMidMs || paramIndex == sd::pHighMs || paramIndex == sd::pGlideMs) && hasS)
            val *= 1000.0;

        return snapParamValue (paramIndex, val);
    }

    MrSpectralDelayView::SpectrumFrame MrSpectralDelayView::analyzeStereoBuffers (const float* preL, const float* preR,
                                                                                  const float* postL, const float* postR,
                                                                                  int numSamples, double sampleRate,
                                                                                  const std::array<float, numBands>& bandEnergy)
    {
        SpectrumFrame frame;
        frame.preDb.fill (-140.0f);
        frame.postDb.fill (-140.0f);
        frame.bandEnergy = bandEnergy;
        frame.sampleRate = sampleRate > 1000.0 ? sampleRate : 48000.0;
        if (numSamples <= 0)
            return frame;

        constexpr int N = sd::analysisFftSize;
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
                // Averaged stereo channel power preserves opposite-polarity stereo energy
                const double avgPower = 0.5 * (reL * reL + imL * imL + reR * reR + imR * imR);
                bins[static_cast<size_t> (k)] = std::sqrt (avgPower) * scale;
            }

            const double binFactor = static_cast<double> (N) / frame.sampleRate;
            constexpr int steps = spectrumPoints - 1;
            for (int i = 0; i <= steps; ++i)
            {
                const double f = kMinAxisHz * std::pow (10.0, 3.0 * static_cast<double> (i) / static_cast<double> (steps));
                const double pos = f * binFactor;
                if (pos >= static_cast<double> (halfN))
                {
                    destDb[static_cast<size_t> (i)] = -140.0f;
                    continue;
                }
                const int j = std::clamp (static_cast<int> (std::floor (pos)), 0, halfN - 1);
                const double frac = pos - static_cast<double> (j);
                double mag = bins[static_cast<size_t> (j)] + (bins[static_cast<size_t> (j + 1)] - bins[static_cast<size_t> (j)]) * frac;
                if (f > 1500.0)
                {
                    const int kLo = std::max (1, static_cast<int> (std::ceil (pos * 0.994)));
                    const int kHi = std::min (halfN, static_cast<int> (std::floor (pos * 1.006)));
                    for (int k = kLo; k <= kHi; ++k)
                        mag = std::max (mag, bins[static_cast<size_t> (k)]);
                }
                destDb[static_cast<size_t> (i)] = static_cast<float> (20.0 * std::log10 (std::max (mag, 1.0e-7)));
            }
        };

        computePowerSpectrum (preL, preR, frame.preDb);
        computePowerSpectrum (postL, postR, frame.postDb);
        frame.valid = true;
        return frame;
    }

    // =========================================================================
    // Child widget definitions
    // =========================================================================
    struct MrSpectralDelayView::HeaderButton final : public juce::Button
    {
        enum class Kind { identity, prevPreset, nextPreset, restore, copyBank };

        HeaderButton (MrSpectralDelayView& o, Kind k, const juce::String& name)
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

        MrSpectralDelayView& owner;
        Kind kind;
    };

    struct MrSpectralDelayView::PresetSelectorButton final : public juce::Button
    {
        explicit PresetSelectorButton (MrSpectralDelayView& o) : juce::Button ("Choose preset"), owner (o)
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
            const float fSz = (s < 0.70f) ? std::clamp (15.5f * s, 9.5f, 22.0f)
                            : (lbl.length() > 21 ? std::clamp (12.4f * s, 9.0f, 24.0f) : std::clamp (13.4f * s, 9.5f, 26.0f));
            g.setColour (colour::text);
            g.setFont (font (fSz, Weight::semibold));
            g.drawText (lbl, inner, juce::Justification::centredLeft, true);

            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (0.5f), 4.0f * s);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrSpectralDelayView& owner;
    };

    struct MrSpectralDelayView::BankToggleButton final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BankToggleButton (MrSpectralDelayView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("A/B comparison bank selector");
            setTooltip ("Switch between comparison Bank A and Bank B (independent 19-parameter snapshots)");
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

            const float fSz = std::clamp ((s < 0.70f ? 16.0f : 14.0f) * s, 9.0f, 26.0f);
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
            if (k == juce::KeyPress::leftKey)  { owner.selectBank (0); return true; }
            if (k == juce::KeyPress::rightKey) { owner.selectBank (1); return true; }
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                owner.selectBank (1 - owner.activeBank);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrSpectralDelayView& owner;
    };

    struct MrSpectralDelayView::ActiveSwitchButton final : public juce::Button
    {
        explicit ActiveSwitchButton (MrSpectralDelayView& o) : juce::Button ("Active"), owner (o)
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
            g.setFont (font (std::clamp ((s < 0.70f ? 15.5f : 13.8f) * s, 9.0f, 26.0f), Weight::semibold));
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

        MrSpectralDelayView& owner;
    };

    struct MrSpectralDelayView::ToolbarButton final : public juce::Button
    {
        enum class Role { tempoSync, tailPolicy, freeze };

        ToolbarButton (MrSpectralDelayView& o, Role r, const juce::String& name)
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
            juce::String lbl;
            bool showChevron = false;
            if (role == Role::tempoSync)
            {
                on = owner.isTempoSyncEnabled();
                lbl = "Tempo sync";
            }
            else if (role == Role::tailPolicy)
            {
                on = false;
                lbl = MrSpectralDelayView::formatParamValue (sd::pTailPolicy, owner.cachedParams[sd::pTailPolicy]);
                showChevron = true;
            }
            else
            {
                on = owner.freezeActive;
                lbl = on ? "Resume" : "Freeze";
            }

            const auto bg = on ? colour::accent : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            const auto border = hasKeyboardFocus (false) ? colour::accent : (on ? colour::accent : owner.cardHairlineColour());
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto fg = on ? colour::onAccent : colour::text;
            const float fSz = std::clamp (12.0f * s, 6.8f, 24.0f);
            g.setColour (fg);
            g.setFont (font (fSz, Weight::semibold));

            if (showChevron)
            {
                auto inner = r.reduced (std::max (3.0f, 10.0f * s), 0.0f);
                const auto chev = inner.removeFromRight (std::max (7.0f, 14.0f * s));
                g.drawText (lbl, inner, juce::Justification::centredLeft, true);
                drawChevronDown (g, chev, colour::textDim, 1.55f);
            }
            else
            {
                g.drawText (lbl, r.reduced (4.0f, 0.0f), juce::Justification::centred, true);
            }
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrSpectralDelayView& owner;
        Role role;
    };

    struct MrSpectralDelayView::CrossoverGuideHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        CrossoverGuideHandle (MrSpectralDelayView& o, int idx) : owner (o), splitIndex (idx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            refreshAccessibility();
        }

        void refreshAccessibility()
        {
            const int pIdx = splitIndex == 0 ? sd::pLowMidHz : sd::pMidHighHz;
            const juce::String name = splitIndex == 0 ? "Low / Mid crossover boundary" : "Mid / High crossover boundary";
            setTitle (name);
            setTooltip (name + " " + utf8Middot() + " "
                        + MrSpectralDelayView::formatParamValue (pIdx, owner.cachedParams[static_cast<size_t> (pIdx)])
                        + " (drag horizontally, Shift fine, arrows nudge, Enter exact, double-click resets)");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float cx = r.getCentreX();
            const auto dimCol = (hovering || dragging || hasKeyboardFocus (false))
                                    ? colour::accent
                                    : owner.scopeAxisTextColour();

            // Vertical dashed guide line inside the spectrum plot
            const float y0 = 5.0f * s;
            const float y1 = r.getHeight() - 2.0f * s;
            const float dashLen = std::max (2.0f, 3.0f * s);
            const float gapLen = std::max (2.0f, 4.0f * s);
            g.setColour (dimCol.withAlpha (hovering || dragging ? 0.90f : 0.56f));
            for (float y = y0; y < y1; y += dashLen + gapLen)
                g.drawLine (cx, y, cx, std::min (y1, y + dashLen), std::max (0.9f, 1.0f * s));

            // Top and bottom triangular boundary pointers
            const float hw = std::max (3.0f, 5.0f * s);
            const float th = std::max (4.0f, 7.0f * s);
            juce::Path topTri;
            topTri.addTriangle (cx - hw, 1.0f * s, cx + hw, 1.0f * s, cx, 1.0f * s + th);
            g.setColour (dimCol);
            g.fillPath (topTri);

            juce::Path botTri;
            botTri.addTriangle (cx - hw, r.getHeight() - 1.0f * s, cx + hw, r.getHeight() - 1.0f * s, cx, r.getHeight() - 1.0f * s - th);
            g.fillPath (botTri);

            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (1.0f), 3.0f * s);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; owner.hoverVisible = false; repaint(); owner.repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int pIdx = splitIndex == 0 ? sd::pLowMidHz : sd::pMidHighHz;
            if (e.mods.isPopupMenu())
            {
                owner.openOverlay (OverlayKind::numericEntry, pIdx);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            const auto vt = owner.computeTransform();
            const auto pt = e.getEventRelativeTo (&owner).position;
            dragStartLogicalX = vt.lx (pt.x);
            dragStartHz = owner.cachedParams[static_cast<size_t> (pIdx)];
            owner.beginCrossoverDrag (splitIndex);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto vt = owner.computeTransform();
            const auto pt = e.getEventRelativeTo (&owner).position;
            const float fine = e.mods.isShiftDown() ? 0.18f : 1.0f;
            const float dx = (vt.lx (pt.x) - dragStartLogicalX) * fine;
            const float baseX = MrSpectralDelayView::freqToLogicalX (dragStartHz);
            owner.updateCrossoverDragLogicalX (splitIndex, baseX + dx);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endCrossoverDrag (false);
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endCrossoverDrag (true);
            }
            const int pIdx = splitIndex == 0 ? sd::pLowMidHz : sd::pMidHighHz;
            owner.writeParam (pIdx, sd::specs()[static_cast<size_t> (pIdx)].defaultValue, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            const int pIdx = splitIndex == 0 ? sd::pLowMidHz : sd::pMidHighHz;
            owner.stepParamByKey (pIdx, wheel.deltaY > 0.0f ? 1 : -1, e.mods.isShiftDown());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const int pIdx = splitIndex == 0 ? sd::pLowMidHz : sd::pMidHighHz;
            if (k == juce::KeyPress::escapeKey && dragging)
            {
                dragging = false;
                owner.endCrossoverDrag (true);
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            if (k.getKeyCode() == juce::KeyPress::leftKey || k.getKeyCode() == juce::KeyPress::downKey)
            {
                owner.stepParamByKey (pIdx, -1, fine);
                return true;
            }
            if (k.getKeyCode() == juce::KeyPress::rightKey || k.getKeyCode() == juce::KeyPress::upKey)
            {
                owner.stepParamByKey (pIdx, 1, fine);
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                owner.openOverlay (OverlayKind::numericEntry, pIdx);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.writeParam (pIdx, sd::specs()[static_cast<size_t> (pIdx)].defaultValue, true);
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
                owner.endCrossoverDrag (false);
            }
            repaint();
        }

        MrSpectralDelayView& owner;
        int splitIndex = 0;
        bool hovering = false;
        bool dragging = false;
        float dragStartLogicalX = 0.0f;
        double dragStartHz = 250.0;
    };

    struct MrSpectralDelayView::BandGainHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        BandGainHandle (MrSpectralDelayView& o, int bandIdx) : owner (o), band (bandIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            refreshAccessibility();
        }

        void refreshAccessibility()
        {
            const int pIdx = sd::pLowGain + 4 * band;
            const juce::String name = juce::String (kBandNames[static_cast<size_t> (band)]) + " spectral gain handle " + juce::String (band + 1);
            setTitle (name);
            setTooltip (name + " " + utf8Middot() + " "
                        + MrSpectralDelayView::formatParamValue (pIdx, owner.cachedParams[static_cast<size_t> (pIdx)])
                        + " (drag vertically for band gain, Shift fine, arrows nudge, Enter exact, double-click resets)");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float cx = r.getCentreX();
            const float cy = r.getCentreY();
            const juce::Colour col = owner.bypassed ? owner.scopeAxisTextColour() : owner.bandScopeColour (band);

            const float outerR = 12.0f * s;
            const float innerR = 9.4f * s;

            if (hovering || dragging)
            {
                const float glowR = 14.0f * s;
                g.setColour (col.withAlpha (0.28f));
                g.fillEllipse (cx - glowR, cy - glowR, glowR * 2.0f, glowR * 2.0f);
            }

            g.setColour (owner.scopeBgMidColour());
            g.fillEllipse (cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f);
            g.setColour (col);
            g.drawEllipse (cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f, std::max (1.0f, 1.2f * s));
            g.fillEllipse (cx - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f);

            g.setColour (colour::onContent);
            g.setFont (font (std::clamp (11.5f * s, 8.0f, 22.0f), Weight::semibold));
            g.drawText (juce::String (band + 1), r, juce::Justification::centred, false);

            if (hasKeyboardFocus (false))
            {
                const float focR = 13.8f * s;
                g.setColour (colour::accent);
                g.drawEllipse (cx - focR, cy - focR, focR * 2.0f, focR * 2.0f, 1.8f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; owner.hoverVisible = false; repaint(); owner.repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int pIdx = sd::pLowGain + 4 * band;
            if (e.mods.isPopupMenu())
            {
                owner.openOverlay (OverlayKind::numericEntry, pIdx);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            const auto vt = owner.computeTransform();
            const auto pt = e.getEventRelativeTo (&owner).position;
            dragStartLogicalY = vt.ly (pt.y);
            dragStartGainDb = owner.cachedParams[static_cast<size_t> (pIdx)];
            owner.beginBandGainDrag (band);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const auto vt = owner.computeTransform();
            const auto pt = e.getEventRelativeTo (&owner).position;
            const float fine = e.mods.isShiftDown() ? 0.18f : 1.0f;
            const float dy = (vt.ly (pt.y) - dragStartLogicalY) * fine;
            const float baseY = MrSpectralDelayView::gainDbToLogicalY (dragStartGainDb);
            owner.updateBandGainDragLogicalY (band, baseY + dy);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endBandGainDrag (false);
                repaint();
            }
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (dragging)
            {
                dragging = false;
                owner.endBandGainDrag (true);
            }
            const int pIdx = sd::pLowGain + 4 * band;
            owner.writeParam (pIdx, sd::specs()[static_cast<size_t> (pIdx)].defaultValue, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            const int pIdx = sd::pLowGain + 4 * band;
            owner.stepParamByKey (pIdx, wheel.deltaY > 0.0f ? 1 : -1, e.mods.isShiftDown());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const int pIdx = sd::pLowGain + 4 * band;
            if (k == juce::KeyPress::escapeKey && dragging)
            {
                dragging = false;
                owner.endBandGainDrag (true);
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            if (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (pIdx, 1, fine);
                return true;
            }
            if (k.getKeyCode() == juce::KeyPress::downKey || k.getKeyCode() == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (pIdx, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                owner.openOverlay (OverlayKind::numericEntry, pIdx);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.writeParam (pIdx, sd::specs()[static_cast<size_t> (pIdx)].defaultValue, true);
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
                owner.endBandGainDrag (false);
            }
            repaint();
        }

        MrSpectralDelayView& owner;
        int band = 0;
        bool hovering = false;
        bool dragging = false;
        float dragStartLogicalY = 0.0f;
        double dragStartGainDb = 0.0;
    };

    struct MrSpectralDelayView::DialControl final : public juce::Component, public juce::SettableTooltipClient
    {
        DialControl (MrSpectralDelayView& o, int slotIdx) : owner (o), slot (slotIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            refreshAccessibility();
        }

        [[nodiscard]] int currentParamIndex() const noexcept { return owner.activeParamForKnobSlot (slot); }

        void refreshAccessibility()
        {
            const int pIdx = currentParamIndex();
            const auto& sp = sd::specs()[static_cast<size_t> (pIdx)];
            const auto& spec = kKnobSlots[static_cast<size_t> (slot)];
            juce::String tip = juce::String (sp.name) + " " + utf8Middot() + " "
                             + MrSpectralDelayView::formatParamValue (pIdx, owner.cachedParams[static_cast<size_t> (pIdx)]);
            if (spec.band >= 0 && spec.freeParam != spec.syncParam && owner.isTempoSyncEnabled())
            {
                const double ms = bandDelayMs (owner.cachedParams, spec.band, owner.effectiveBpm());
                tip += " " + utf8Middot() + " " + juce::String (juce::roundToInt (ms)) + " ms";
            }
            tip += " (drag vertically, Shift fine, scroll, arrows, Enter exact, double-click resets)";
            setTitle (sp.name);
            setTooltip (tip);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float cx = r.getCentreX();
            const float cy = r.getCentreY();
            const auto& spec = kKnobSlots[static_cast<size_t> (slot)];
            const int pIdx = currentParamIndex();
            const auto& sp = sd::specs()[static_cast<size_t> (pIdx)];
            const double val = static_cast<double> (owner.cachedParams[static_cast<size_t> (pIdx)]);
            const bool bipolar = sp.min < 0.0f;

            const float faceR = spec.faceRadius * s;
            const float arcR = (spec.faceRadius + 5.0f) * s;
            const float strokeW = (spec.isMaster ? 5.0f : spec.isBandGain ? 3.8f : 3.2f) * s;
            const juce::Colour toneCol = owner.bypassed ? colour::textDim : owner.knobAccentColour (slot);
            const float angleDeg = angleDegForParam (pIdx, val);
            const float zeroDeg = bipolar ? 0.0f : -135.0f;

            // Radial tick marks
            if (spec.isMaster)
            {
                // 37 ticks (-18..+18 dB), 122 px outer tick scale (r = 56..61)
                for (int j = -18; j <= 18; ++j)
                {
                    const bool isZero = (j == 0);
                    const bool isMajor = (j % 3 == 0);
                    const float deg = 7.5f * static_cast<float> (j);
                    const auto p0 = polarPoint (cx, cy, 56.0f * s, deg);
                    const auto p1 = polarPoint (cx, cy, (isMajor ? 61.0f : 58.0f) * s, deg);
                    g.setColour (isZero ? toneCol : isMajor ? colour::textDim : owner.cardStrokeColour());
                    g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.65f, (isMajor ? 1.5f : 0.8f) * s));
                }
            }
            else
            {
                for (int j = 0; j <= 12; ++j)
                {
                    const float deg = -135.0f + 22.5f * static_cast<float> (j);
                    const auto p0 = polarPoint (cx, cy, arcR + 4.0f * s, deg);
                    const auto p1 = polarPoint (cx, cy, arcR + 6.0f * s, deg);
                    g.setColour (owner.cardStrokeColour());
                    g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.6f, 1.0f * s));
                }
            }

            // Soft drop shadow
            {
                const float shR = faceR + 6.0f * s;
                const float shY = cy + 5.0f * s;
                juce::ColourGradient sh (colour::canvas.withAlpha (0.88f), cx, shY,
                                         colour::canvas.withAlpha (0.0f), cx, shY + shR, true);
                g.setGradientFill (sh);
                g.fillEllipse (cx - shR, shY - shR, shR * 2.0f, shR * 2.0f);
            }

            // Arc track recess + ring track
            const float startRad = static_cast<float> (-135.0 * kPi / 180.0);
            const float endRad = static_cast<float> (135.0 * kPi / 180.0);
            {
                juce::Path track;
                track.addCentredArc (cx, cy, arcR, arcR, 0.0f, startRad, endRad, true);
                g.setColour (colour::canvas);
                g.strokePath (track, juce::PathStrokeType (strokeW + 2.0f * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (colour::lineStrong);
                g.strokePath (track, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Active value arc
            if (std::abs (angleDeg - zeroDeg) > 0.2f)
            {
                const float a0 = static_cast<float> (std::min (zeroDeg, angleDeg) * kPi / 180.0);
                const float a1 = static_cast<float> (std::max (zeroDeg, angleDeg) * kPi / 180.0);
                juce::Path activeArc;
                activeArc.addCentredArc (cx, cy, arcR, arcR, 0.0f, a0, a1, true);
                g.setColour (toneCol);
                g.strokePath (activeArc, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Machined bevel & crown face
            {
                juce::ColourGradient bevel (colour::controlHover.interpolatedWith (colour::text, spec.isMaster ? 0.65f : 0.40f),
                                            cx, cy - faceR,
                                            colour::controlHover.interpolatedWith (colour::text, spec.isMaster ? 0.30f : 0.18f),
                                            cx, cy + faceR, false);
                bevel.addColour (0.33, colour::controlHover.interpolatedWith (colour::text, spec.isMaster ? 0.24f : 0.0f));
                bevel.addColour (0.67, colour::controlHover.interpolatedWith (colour::canvas, 0.66f));
                g.setGradientFill (bevel);
                g.fillEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f);
                g.setColour (colour::canvas);
                g.drawEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f, std::max (0.8f, 1.1f * s));
            }

            const float crownR = faceR - (spec.isMaster ? 4.0f : 2.0f) * s;
            {
                juce::ColourGradient crown (colour::controlHover.interpolatedWith (colour::text, 0.15f),
                                            cx - crownR * 0.08f, cy - crownR * 0.42f,
                                            colour::controlHover.interpolatedWith (colour::canvas, 0.78f),
                                            cx + crownR * 0.75f, cy + crownR * 0.85f, true);
                crown.addColour (0.50, colour::controlHover.interpolatedWith (colour::text, 0.05f));
                g.setGradientFill (crown);
                g.fillEllipse (cx - crownR, cy - crownR, crownR * 2.0f, crownR * 2.0f);
                g.setColour (colour::controlHover.interpolatedWith (colour::canvas, 0.50f));
                g.drawEllipse (cx - crownR, cy - crownR, crownR * 2.0f, crownR * 2.0f, std::max (0.6f, 1.0f * s));
            }

            if (spec.isMaster)
            {
                // Fine knurled rim & machined inner ring + upright "Gain" label on face
                for (int deg = 0; deg < 360; deg += 4)
                {
                    const auto p0 = polarPoint (cx, cy, 41.5f * s, static_cast<float> (deg));
                    const auto p1 = polarPoint (cx, cy, 44.0f * s, static_cast<float> (deg));
                    g.setColour (colour::controlHover.interpolatedWith (colour::text, (deg % 8 == 0) ? 0.28f : 0.09f));
                    g.drawLine (p0.x, p0.y, p1.x, p1.y, std::max (0.5f, 0.8f * s));
                }
                {
                    juce::Path sheen;
                    sheen.addCentredArc (cx, cy, 38.0f * s, 38.0f * s, 0.0f,
                                         static_cast<float> (-65.0 * kPi / 180.0),
                                         static_cast<float> (65.0 * kPi / 180.0), true);
                    g.setColour (colour::controlHover.interpolatedWith (colour::text, 0.22f));
                    g.strokePath (sheen, juce::PathStrokeType (std::max (0.5f, 0.8f * s)));
                }
                g.setColour (colour::controlHover.interpolatedWith (colour::text, 0.12f));
                g.drawEllipse (cx - 32.0f * s, cy - 32.0f * s, 64.0f * s, 64.0f * s, std::max (0.5f, 0.8f * s));

                g.setColour (colour::text);
                g.setFont (font (std::clamp (17.0f * s, 10.0f, 34.0f), Weight::semibold));
                g.drawText ("Gain", juce::Rectangle<float> (cx - 30.0f * s, cy - 13.0f * s, 60.0f * s, 26.0f * s),
                            juce::Justification::centred, false);
            }

            // Rotating pointer needle + glowing tip dot on arc
            const auto p0 = polarPoint (cx, cy, faceR * 0.55f, angleDeg);
            const auto p1 = polarPoint (cx, cy, faceR * 0.86f, angleDeg);
            const float needleW = std::max (1.4f, (spec.isMaster ? 3.8f : spec.isBandGain ? 3.2f : 2.5f) * s);
            g.setColour (spec.isMaster ? toneCol : colour::text);
            g.drawLine (p0.x, p0.y, p1.x, p1.y, needleW);

            const auto tip = polarPoint (cx, cy, arcR, angleDeg);
            const float tipR = std::max (1.8f, (spec.isMaster ? 4.3f : spec.isBandGain ? 3.3f : 2.7f) * s);
            g.setColour (toneCol);
            g.fillEllipse (tip.x - tipR, tip.y - tipR, tipR * 2.0f, tipR * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (tip.x - tipR, tip.y - tipR, tipR * 2.0f, tipR * 2.0f, std::max (0.6f, 0.8f * s));

            if (hasKeyboardFocus (false))
            {
                const float focR = (spec.isMaster ? 63.0f : spec.faceRadius + 12.5f) * s;
                g.setColour (colour::accent);
                g.drawEllipse (cx - focR, cy - focR, focR * 2.0f, focR * 2.0f, 1.8f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int pIdx = currentParamIndex();
            if (e.mods.isPopupMenu())
            {
                owner.openOverlay (isChoiceParam (pIdx) ? OverlayKind::choicePicker : OverlayKind::numericEntry, pIdx);
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            gestureStarted = false;
            dragStartY = e.position.y;
            dragParamIndex = pIdx;
            dragStartValue = owner.cachedParams[static_cast<size_t> (pIdx)];
            dragGestureChannel = owner.channel();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float dy = dragStartY - e.position.y;
            if (! gestureStarted && std::abs (dy) < 1.5f)
                return;
            const int pIdx = dragParamIndex;
            if (! gestureStarted)
            {
                owner.studio.checkpoint();
                owner.studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                                owner.effectId, kParamIds[static_cast<size_t> (pIdx)], true);
                gestureStarted = true;
            }
            const float s = std::max (0.5f, owner.currentScale());
            const double dyLog = static_cast<double> (dy) / static_cast<double> (s);
            const double fine = e.mods.isShiftDown() ? 0.18 : 1.0;
            const double d = dyLog * fine;
            const auto& sp = sd::specs()[static_cast<size_t> (pIdx)];
            const double lo = static_cast<double> (sp.min);
            const double hi = static_cast<double> (sp.max);
            double next = dragStartValue;
            if (sp.choices != nullptr)
                next = dragStartValue + d / 14.0;
            else if (sp.logarithmic && lo > 0.0)
                next = dragStartValue * std::pow (hi / lo, d / 220.0);
            else if (isDbParam (pIdx))
                next = dragStartValue + d * 0.12;
            else
                next = dragStartValue + d * (hi - lo) / 180.0;

            owner.writeParam (pIdx, static_cast<float> (MrSpectralDelayView::snapParamValue (pIdx, next)), false);
        }

        void mouseUp (const juce::MouseEvent&) override { closeGesture(); }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            closeGesture();
            const int pIdx = currentParamIndex();
            owner.writeParam (pIdx, sd::specs()[static_cast<size_t> (pIdx)].defaultValue, true);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            owner.stepParamByKey (currentParamIndex(), wheel.deltaY > 0.0f ? 1 : -1, e.mods.isShiftDown());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const int pIdx = currentParamIndex();
            const bool fine = k.getModifiers().isShiftDown();
            if (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::rightKey)
            {
                owner.stepParamByKey (pIdx, 1, fine);
                return true;
            }
            if (k.getKeyCode() == juce::KeyPress::downKey || k.getKeyCode() == juce::KeyPress::leftKey)
            {
                owner.stepParamByKey (pIdx, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                owner.openOverlay (isChoiceParam (pIdx) ? OverlayKind::choicePicker : OverlayKind::numericEntry, pIdx);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.writeParam (pIdx, sd::specs()[static_cast<size_t> (pIdx)].defaultValue, true);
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
                                                owner.effectId, kParamIds[static_cast<size_t> (dragParamIndex)], false);
                gestureStarted = false;
            }
            dragging = false;
        }

        MrSpectralDelayView& owner;
        int slot = 0;
        bool dragging = false;
        bool gestureStarted = false;
        float dragStartY = 0.0f;
        int dragParamIndex = 0;
        double dragStartValue = 0.0;
        int dragGestureChannel = -1;
    };

    struct MrSpectralDelayView::ReadoutPillButton final : public juce::Button
    {
        ReadoutPillButton (MrSpectralDelayView& o, int slotIdx)
            : juce::Button ("Edit value"), owner (o), slot (slotIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            refreshAccessibility();
        }

        void refreshAccessibility()
        {
            const int pIdx = owner.activeParamForKnobSlot (slot);
            const auto& sp = sd::specs()[static_cast<size_t> (pIdx)];
            const juce::String valStr = MrSpectralDelayView::formatParamValue (pIdx, owner.cachedParams[static_cast<size_t> (pIdx)]);
            setTitle ("Edit " + juce::String (sp.name) + " " + valStr);
            setTooltip ("Click to enter an exact value for " + juce::String (sp.name) + " (" + valStr + ")");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const auto& spec = kKnobSlots[static_cast<size_t> (slot)];
            const int pIdx = owner.activeParamForKnobSlot (slot);

            const auto bg = down ? colour::controlDown : highlighted ? colour::controlHover.interpolatedWith (colour::canvas, 0.55f) : colour::canvas;
            g.setColour (bg);
            g.fillRoundedRectangle (r, 5.0f * s);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.cardHairlineColour());
            g.drawRoundedRectangle (r, 5.0f * s, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const juce::Colour valCol = owner.bypassed ? colour::textDim : owner.knobAccentColour (slot);
            const float fSz = std::clamp ((spec.isMaster ? 15.0f : spec.isBottomSide ? 12.8f : 12.1f) * s, 8.5f, 30.0f);
            g.setColour (valCol);
            g.setFont (monoFont (fSz));
            g.drawText (MrSpectralDelayView::formatParamValue (pIdx, owner.cachedParams[static_cast<size_t> (pIdx)]),
                        r.reduced (2.0f, 0.0f), juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrSpectralDelayView& owner;
        int slot = 0;
    };

    struct MrSpectralDelayView::FooterActionButton final : public juce::Button
    {
        enum class Kind { controls, init, save, del, help, look, undo, redo, zoom };

        FooterActionButton (MrSpectralDelayView& o, Kind k, const juce::String& name)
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
            const float fSz = std::clamp (12.0f * s, 6.8f, 24.0f);

            if (kind == Kind::controls)
            {
                const bool open = owner.isControlsDrawerOpen();
                const auto bg = open ? colour::accent : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
                g.setColour (bg);
                g.fillRoundedRectangle (r.reduced (0.5f), 6.0f * s);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.cardStrokeColour());
                g.drawRoundedRectangle (r.reduced (0.5f), 6.0f * s, hasKeyboardFocus (false) ? 1.8f : 1.0f);

                const auto icCol = open ? colour::onAccent : colour::textDim;
                const auto txtCol = open ? colour::onAccent : colour::text;
                auto inner = r.reduced (std::max (2.5f, 7.0f * s), 0.0f);
                const float ic = std::clamp (14.0f * s, 6.5f, 26.0f);
                drawListDetailsIcon (g, inner.removeFromLeft (ic + 1.5f * s).withSizeKeepingCentre (ic, ic), icCol, 1.55f);
                inner.removeFromLeft (2.5f * s);
                g.setColour (txtCol);
                g.setFont (font (fSz, Weight::semibold));
                g.drawText ("Controls " + utf8Middot() + " 19", inner, juce::Justification::centredLeft, true);
                return;
            }

            if ((highlighted || down) && isEnabled())
            {
                g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.55f));
                g.fillRoundedRectangle (r.reduced (1.0f), 6.0f * s);
            }

            if (kind == Kind::undo || kind == Kind::redo)
            {
                const auto col = isEnabled() ? colour::textDim : colour::textFaint.withAlpha (0.48f);
                const float ic = std::clamp (17.0f * s, 9.0f, 32.0f);
                drawCurvedUndoRedoIcon (g, r.withSizeKeepingCentre (ic, ic), kind == Kind::redo, col, 1.7f);
            }
            else if (kind == Kind::init || kind == Kind::del)
            {
                const auto col = (kind == Kind::del && ! isEnabled()) ? colour::textFaint : colour::text;
                g.setColour (col);
                g.setFont (font (fSz, Weight::semibold));
                g.drawText (kind == Kind::init ? "Init" : "Delete", r, juce::Justification::centred, true);
            }
            else if (kind == Kind::save)
            {
                auto inner = r.reduced (std::max (2.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (14.0f * s, 6.5f, 26.0f);
                drawFloppySaveIcon (g, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.6f);
                inner.removeFromLeft (std::max (2.0f, 4.0f * s));
                g.setColour (colour::text);
                g.setFont (font (fSz, Weight::semibold));
                g.drawText ("Save", inner, juce::Justification::centredLeft, true);
            }
            else if (kind == Kind::help)
            {
                auto inner = r.reduced (std::max (3.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (15.0f * s, 8.0f, 28.0f);
                drawInfoCircleIcon (g, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.6f);
                inner.removeFromLeft (4.0f * s);
                g.setColour (colour::textDim);
                g.setFont (font (fSz, Weight::semibold));
                g.drawText ("Help", inner, juce::Justification::centredLeft, true);
            }
            else if (kind == Kind::look)
            {
                auto inner = r.reduced (std::max (3.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (16.5f * s, 9.0f, 30.0f);
                tabler::draw (g, tabler::Icon::palette, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.7f);
                inner.removeFromLeft (5.0f * s);
                g.setColour (colour::textDim);
                g.setFont (font (fSz, Weight::semibold));
                g.drawText (currentLook().name, inner, juce::Justification::centredLeft, true);
            }
            else if (kind == Kind::zoom)
            {
                auto inner = r.reduced (std::max (3.0f, 5.0f * s), 0.0f);
                const float ic = std::clamp (16.0f * s, 9.0f, 30.0f);
                tabler::draw (g, tabler::Icon::zoomIn, inner.removeFromLeft (ic).withSizeKeepingCentre (ic, ic), colour::textDim, 1.7f);
                inner.removeFromLeft (4.0f * s);
                const auto chev = inner.removeFromRight (std::max (10.0f, 14.0f * s));
                g.setColour (colour::text);
                g.setFont (font (std::clamp (12.5f * s, 8.5f, 24.0f), Weight::semibold));
                g.drawText (juce::String (juce::roundToInt (owner.currentScale() * 100.0f)) + "%",
                            inner, juce::Justification::centredLeft, false);
                drawChevronDown (g, chev, colour::textDim, 1.55f);
            }

            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (0.5f), 6.0f * s);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrSpectralDelayView& owner;
        Kind kind;
    };

    struct MrSpectralDelayView::ResizeGripControl final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeGripControl (MrSpectralDelayView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setTitle ("Resize plug-in window");
            setTooltip ("Drag to resize (50% to 200%); double-click to reset to 100%");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            if (hovering || dragging)
            {
                g.setColour (colour::controlHover.withAlpha (0.55f));
                g.fillRoundedRectangle (r.reduced (2.0f), 6.0f * s);
            }
            const float ic = std::clamp (17.5f * s, 9.0f, 34.0f);
            tabler::draw (g, tabler::Icon::resizeCorner, r.withSizeKeepingCentre (ic, ic),
                          hovering || dragging ? colour::accent : colour::textDim, 1.8f);
            if (hasKeyboardFocus (false))
                drawFocusRing (g, r.reduced (1.0f), 6.0f * s);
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

        MrSpectralDelayView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================
    // Owner-contained non-modal overlay (strictly inside MrSpectralDelayView)
    // =========================================================================
    struct MrSpectralDelayView::OwnerOverlay final : public juce::Component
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

        struct ParamDrawerRow final : public juce::Component
        {
            ParamDrawerRow (MrSpectralDelayView& o, int idx) : owner (o), paramIdx (idx)
            {
                const auto& sp = sd::specs()[static_cast<size_t> (idx)];
                if (sp.toggle)
                {
                    toggleBtn = std::make_unique<juce::TextButton> ("Off");
                    toggleBtn->setClickingTogglesState (true);
                    toggleBtn->setTitle (sp.name);
                    toggleBtn->onClick = [this]
                    {
                        owner.writeParam (paramIdx, toggleBtn->getToggleState() ? 1.0f : 0.0f, true);
                        syncValue();
                    };
                    addAndMakeVisible (*toggleBtn);
                }
                else if (sp.choices != nullptr)
                {
                    combo = std::make_unique<juce::ComboBox>();
                    combo->setTitle (sp.name);
                    const int cnt = dsp::choiceCount (sp);
                    for (int i = 0; i < cnt; ++i)
                        combo->addItem (juce::String (dsp::choiceName (sp, static_cast<float> (i))), i + 1);
                    combo->onChange = [this]
                    {
                        if (! syncing && combo->getSelectedId() > 0)
                            owner.writeParam (paramIdx, static_cast<float> (combo->getSelectedId() - 1), true);
                    };
                    addAndMakeVisible (*combo);
                }
                else
                {
                    slider = std::make_unique<juce::Slider>();
                    slider->setSliderStyle (juce::Slider::LinearHorizontal);
                    slider->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                    slider->setRange (sp.min, sp.max, 0.0);
                    slider->setDoubleClickReturnValue (true, sp.defaultValue);
                    if (sp.logarithmic && sp.min > 0.0f)
                        slider->setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (sp.min) * static_cast<double> (sp.max)));
                    slider->setTitle (sp.name);
                    slider->onDragStart = [this]
                    {
                        owner.studio.checkpoint();
                        gestureCh = owner.channel();
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, gestureCh,
                                                        owner.effectId, kParamIds[static_cast<size_t> (paramIdx)], true);
                    };
                    slider->onDragEnd = [this]
                    {
                        owner.studio.automationGesture (model::AutomationTarget::effectParam, gestureCh,
                                                        owner.effectId, kParamIds[static_cast<size_t> (paramIdx)], false);
                    };
                    slider->onValueChange = [this]
                    {
                        if (! syncing)
                        {
                            const float v = static_cast<float> (MrSpectralDelayView::snapParamValue (paramIdx, slider->getValue()));
                            owner.writeParam (paramIdx, v, false);
                            repaint();
                        }
                    };
                    addAndMakeVisible (*slider);
                }
                syncValue();
            }

            void syncValue()
            {
                syncing = true;
                const float v = owner.cachedParams[static_cast<size_t> (paramIdx)];
                if (toggleBtn != nullptr)
                {
                    const bool on = v >= 0.5f;
                    toggleBtn->setToggleState (on, juce::dontSendNotification);
                    toggleBtn->setButtonText (on ? "On" : "Off");
                }
                else if (combo != nullptr)
                {
                    combo->setSelectedId (static_cast<int> (std::lround (v)) + 1, juce::dontSendNotification);
                }
                else if (slider != nullptr && ! slider->isMouseButtonDown())
                {
                    slider->setValue (v, juce::dontSendNotification);
                }
                syncing = false;
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds();
                g.setColour (colour::hairline);
                g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);
                auto left = r.removeFromLeft (130);
                g.setColour (colour::text);
                g.setFont (font (12.2f, Weight::medium));
                g.drawText (sd::specs()[static_cast<size_t> (paramIdx)].name, left.reduced (4, 0), juce::Justification::centredLeft, true);
                auto right = r.removeFromRight (96);
                g.setColour (colour::accent);
                g.setFont (monoFont (11.8f));
                g.drawText (MrSpectralDelayView::formatParamValue (paramIdx, owner.cachedParams[static_cast<size_t> (paramIdx)]),
                            right.reduced (4, 0), juce::Justification::centredRight, true);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromLeft (134);
                r.removeFromRight (100);
                auto ctrl = r.reduced (4, 4);
                if (toggleBtn != nullptr)
                    toggleBtn->setBounds (ctrl.withWidth (std::min (84, ctrl.getWidth())));
                else if (combo != nullptr)
                    combo->setBounds (ctrl);
                else if (slider != nullptr)
                    slider->setBounds (ctrl);
            }

            MrSpectralDelayView& owner;
            int paramIdx = 0;
            int gestureCh = -1;
            bool syncing = false;
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::ComboBox> combo;
            std::unique_ptr<juce::TextButton> toggleBtn;
        };

        explicit OwnerOverlay (MrSpectralDelayView& o) : owner (o)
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
            drawerRows.clear();
            actionButtons.clear();
            choiceButtons.clear();
            editors.clear();
            editorParamIndices.clear();
            searchEditor.reset();
            errorLabel.clear();

            if (kind == OverlayKind::controlsDrawer)
            {
                titleText = "Mr Spectral Delay " + utf8Middot() + " All Controls (19) " + utf8Middot() + " Bank " + (owner.activeBank == 0 ? "A" : "B");
                for (int idx : kDrawerOrder)
                {
                    auto* row = drawerRows.add (new ParamDrawerRow (owner, idx));
                    content.addAndMakeVisible (row);
                }
            }
            else if (kind == OverlayKind::presetPicker)
            {
                titleText = "Mr Spectral Delay Presets";
                searchEditor = std::make_unique<juce::TextEditor>();
                searchEditor->setTextToShowWhenEmpty ("Search presets by name or group...", colour::textDim);
                searchEditor->setTitle ("Search presets");
                searchEditor->onTextChange = [this] { populatePresetChoices(); };
                searchEditor->onEscapeKey = [this] { owner.closeOverlay(); };
                content.addAndMakeVisible (*searchEditor);
                populatePresetChoices();
            }
            else if (kind == OverlayKind::choicePicker && targetParam >= 0 && targetParam < numParams)
            {
                const auto& sp = sd::specs()[static_cast<size_t> (targetParam)];
                titleText = juce::String (sp.name);
                const int curIdx = static_cast<int> (std::lround (owner.cachedParams[static_cast<size_t> (targetParam)]));
                const int count = dsp::choiceCount (sp);
                for (int i = 0; i < count; ++i)
                {
                    const juce::String prefix = (i == curIdx) ? "* " : "";
                    auto* b = choiceButtons.add (new juce::TextButton (prefix + juce::String (dsp::choiceName (sp, static_cast<float> (i)))));
                    b->onClick = [this, targetParam, i]
                    {
                        owner.writeParam (targetParam, static_cast<float> (i), true);
                        owner.closeOverlay();
                    };
                    content.addAndMakeVisible (b);
                }
            }
            else if (kind == OverlayKind::numericEntry && targetParam >= 0 && targetParam < numParams)
            {
                const auto& sp = sd::specs()[static_cast<size_t> (targetParam)];
                titleText = juce::String (sp.name) + " " + utf8Middot() + " Exact Entry";
                editorParamIndices = { targetParam };
                auto* ed = editors.add (new juce::TextEditor());
                ed->setTitle (sp.name);
                ed->setText (MrSpectralDelayView::formatParamValue (targetParam, owner.cachedParams[static_cast<size_t> (targetParam)]), false);
                ed->setSelectAllWhenFocused (true);
                ed->onReturnKey = [this] { commitNumericEntry(); };
                ed->onEscapeKey = [this] { owner.closeOverlay(); };
                content.addAndMakeVisible (ed);

                auto* defBtn = actionButtons.add (new juce::TextButton ("Default"));
                defBtn->onClick = [this, targetParam]
                {
                    if (! editors.isEmpty())
                        editors[0]->setText (MrSpectralDelayView::formatParamValue (targetParam, sd::specs()[static_cast<size_t> (targetParam)].defaultValue), false);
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
                ed->setTextToShowWhenEmpty ("My spectral delay", colour::textDim);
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
                titleText = "Mr Spectral Delay " + utf8Middot() + " Guide & Controls";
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
            for (auto* row : drawerRows)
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
                    && ! entry.group.toLowerCase().contains (query)
                    && ! entry.description.toLowerCase().contains (query))
                    continue;
                const bool active = (static_cast<int> (i) == owner.currentPresetIndex);
                const juce::String label = (active ? "* " : "") + entry.name
                                         + (entry.group.isNotEmpty() ? ("  [" + entry.group + "]") : "");
                auto* b = choiceButtons.add (new juce::TextButton (label));
                if (entry.description.isNotEmpty())
                    b->setTooltip (entry.description);
                b->onClick = [this, i]
                {
                    const bool preserveGain = owner.presetList[i].isFactory && ! owner.presetList[i].isInit;
                    owner.applyPresetAtIndex (static_cast<int> (i), preserveGain);
                    owner.closeOverlay();
                };
                content.addAndMakeVisible (b);
            }
            layoutContent();
            content.repaint();
        }

        void commitNumericEntry()
        {
            if (editors.isEmpty() || editorParamIndices.empty())
                return;
            if (owner.commitValueText (editorParamIndices[0], editors[0]->getText()))
                owner.closeOverlay();
            else
            {
                errorLabel = "Enter a valid numeric value within range.";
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
            const auto* guide = guides::find ("mr-spectral-delay");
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
                helpBlocks.push_back ({ "Mr Spectral Delay", true, false });
                helpBlocks.push_back ({ "Three-band stereo delay with Linkwitz-Riley 24 dB/oct crossovers, independent band Time/Division, Feedback and Gain, and post-mix Overall Gain.", false, false });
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
            int cardW = std::min (maxW, 480);
            int cardH = std::min (maxH, 360);
            if (currentKind == OverlayKind::controlsDrawer) { cardW = std::min (maxW, 600); cardH = std::min (maxH, 460); }
            else if (currentKind == OverlayKind::helpGuide) { cardW = std::min (maxW, 600); cardH = std::min (maxH, 450); }
            else if (currentKind == OverlayKind::lookPicker) { cardW = std::min (maxW, 540); cardH = std::min (maxH, 400); }
            else if (currentKind == OverlayKind::presetPicker) { cardW = std::min (maxW, 560); cardH = std::min (maxH, 400); }
            else if (currentKind == OverlayKind::choicePicker) { cardW = std::min (maxW, 420); cardH = std::min (maxH, 280); }
            else if (currentKind == OverlayKind::deletePreset || currentKind == OverlayKind::savePreset || currentKind == OverlayKind::numericEntry)
            {
                cardW = std::min (maxW, 420);
                cardH = std::min (maxH, 200);
            }
            return full.withSizeKeepingCentre (cardW, cardH);
        }

        void layoutContent()
        {
            const int cw = std::max (180, viewport.getWidth() - viewport.getScrollBarThickness() - 4);
            int y = 6;
            if (currentKind == OverlayKind::controlsDrawer)
            {
                for (auto* row : drawerRows)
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
            else if (currentKind == OverlayKind::choicePicker || currentKind == OverlayKind::lookPicker)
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
                if (! editors.isEmpty())
                {
                    editors[0]->setBounds (cw - 146, y, 140, 28);
                    y += 42;
                }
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

            if (currentKind == OverlayKind::numericEntry && ! editorParamIndices.empty())
            {
                const int idx = editorParamIndices[0];
                const auto& sp = sd::specs()[static_cast<size_t> (idx)];
                const auto body = viewport.getBounds();
                const int y = body.getY() + 6 - viewport.getViewPositionY();
                const juce::String unit = std::strlen (sp.unit) > 0 ? (" (" + juce::String (sp.unit) + ")") : juce::String();
                g.setColour (colour::text);
                g.setFont (font (12.5f, Weight::medium));
                g.drawText (juce::String (sp.name) + unit, body.getX() + 6, y, body.getWidth() - 160, 28, juce::Justification::centredLeft, true);
                if (idx == sd::pOutputGainDb)
                {
                    g.setColour (colour::textDim);
                    g.setFont (font (11.2f, Weight::regular));
                    g.drawText ("Applies after dry/wet mix; outside feedback loops.",
                                body.getX() + 6, y + 36, body.getWidth() - 12, 20, juce::Justification::centredLeft, true);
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
            else if (currentKind == OverlayKind::presetPicker)
            {
                g.setColour (colour::textDim);
                g.setFont (font (11.0f, Weight::regular));
                g.drawText ("Six factory presets " + utf8Middot() + " Factory changes preserve Overall Gain.",
                            cardBounds().reduced (14, 6).removeFromBottom (16), juce::Justification::centredLeft, true);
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
            auto body = card.reduced (12, 10).withTrimmedTop (42);
            if (currentKind == OverlayKind::presetPicker)
                body = body.withTrimmedBottom (18);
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

        MrSpectralDelayView& owner;
        OverlayKind currentKind = OverlayKind::none;
        int target = -1;
        juce::String titleText;
        juce::String errorLabel;
        juce::TextButton closeBtn;
        juce::Viewport viewport;
        ScrollContent content;
        juce::OwnedArray<ParamDrawerRow> drawerRows;
        juce::OwnedArray<juce::TextButton> choiceButtons;
        juce::OwnedArray<juce::TextButton> actionButtons;
        juce::OwnedArray<juce::TextEditor> editors;
        std::vector<int> editorParamIndices;
        std::unique_ptr<juce::TextEditor> searchEditor;
        std::vector<HelpBlock> helpBlocks;
    };

    // =========================================================================
    // Construction & lifecycle
    // =========================================================================
    MrSpectralDelayView::MrSpectralDelayView (Studio& s, model::Id id)
        : studio (s),
          effectId (id),
          cachedParams (defaultParamArray()),
          loadedPresetBaseline (defaultParamArray()),
          tapSnapshot (std::make_unique<sd::AnalysisSnapshot>())
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        setTitle ("Mr Spectral Delay");

        bankParams[0] = cachedParams;
        bankParams[1] = cachedParams;
        bankBaseline[0] = cachedParams;
        bankBaseline[1] = cachedParams;

        // Header controls
        identityBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::identity, "Choose Look");
        identityBtn->setTooltip ("Mr Spectral Delay " + utf8Middot() + " Click to choose Look");
        identityBtn->onClick = [this] { openOverlay (OverlayKind::lookPicker); };
        addAndMakeVisible (*identityBtn);

        prevPresetBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::prevPreset, "Previous preset");
        prevPresetBtn->setTooltip ("Load previous preset");
        prevPresetBtn->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetBtn);

        presetSelectorBtn = std::make_unique<PresetSelectorButton> (*this);
        presetSelectorBtn->setTooltip ("Browse and search factory and user presets");
        presetSelectorBtn->onClick = [this] { openOverlay (OverlayKind::presetPicker); };
        addAndMakeVisible (*presetSelectorBtn);

        nextPresetBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::nextPreset, "Next preset");
        nextPresetBtn->setTooltip ("Load next preset");
        nextPresetBtn->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetBtn);

        restoreBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::restore, "Restore current preset");
        restoreBtn->setTooltip ("Restore the active bank to its loaded preset");
        restoreBtn->onClick = [this] { restoreActiveBankToPreset(); };
        addAndMakeVisible (*restoreBtn);

        bankToggle = std::make_unique<BankToggleButton> (*this);
        addAndMakeVisible (*bankToggle);

        copyBankBtn = std::make_unique<HeaderButton> (*this, HeaderButton::Kind::copyBank, "Copy active bank");
        copyBankBtn->setTooltip ("Copy Bank A to Bank B");
        copyBankBtn->onClick = [this] { copyActiveBankToOther(); };
        addAndMakeVisible (*copyBankBtn);

        activeSwitch = std::make_unique<ActiveSwitchButton> (*this);
        activeSwitch->onClick = [this] { toggleActiveBypass(); };
        addAndMakeVisible (*activeSwitch);

        // Analyzer toolbar controls
        syncBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Role::tempoSync, "Tempo sync");
        syncBtn->setTooltip ("Switch all three bands between free milliseconds and musical note divisions");
        syncBtn->onClick = [this] { setTempoSyncEnabled (! isTempoSyncEnabled()); };
        addAndMakeVisible (*syncBtn);

        tailBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Role::tailPolicy, "Tail Policy");
        tailBtn->setTooltip ("Natural Decay retains echoes after stop; Clear on Stop fades and clears delay memory");
        tailBtn->onClick = [this] { openOverlay (OverlayKind::choicePicker, sd::pTailPolicy); };
        addAndMakeVisible (*tailBtn);

        freezeBtn = std::make_unique<ToolbarButton> (*this, ToolbarButton::Role::freeze, "Freeze spectrum");
        freezeBtn->setTooltip ("Hold live spectrum traces while controls and audio remain active");
        freezeBtn->onClick = [this] { setFreeze (! freezeActive); };
        addAndMakeVisible (*freezeBtn);

        // Interactive spectrum handles: crossover boundaries first, numbered band gain handles on top (priority!)
        for (int k = 0; k < 2; ++k)
        {
            crossoverHandles[static_cast<size_t> (k)] = std::make_unique<CrossoverGuideHandle> (*this, k);
            addAndMakeVisible (*crossoverHandles[static_cast<size_t> (k)]);
        }
        for (int k = 0; k < numBands; ++k)
        {
            bandHandles[static_cast<size_t> (k)] = std::make_unique<BandGainHandle> (*this, k);
            addAndMakeVisible (*bandHandles[static_cast<size_t> (k)]);
        }

        // 14 rotary dials + 14 clickable readout pills
        for (int j = 0; j < numVisibleKnobs; ++j)
        {
            dials[static_cast<size_t> (j)] = std::make_unique<DialControl> (*this, j);
            addAndMakeVisible (*dials[static_cast<size_t> (j)]);

            readouts[static_cast<size_t> (j)] = std::make_unique<ReadoutPillButton> (*this, j);
            readouts[static_cast<size_t> (j)]->onClick = [this, j]
            {
                const int pIdx = activeParamForKnobSlot (j);
                openOverlay (isChoiceParam (pIdx) ? OverlayKind::choicePicker : OverlayKind::numericEntry, pIdx);
            };
            addAndMakeVisible (*readouts[static_cast<size_t> (j)]);
        }

        // Footer controls
        controlsBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::controls, "Controls");
        controlsBtn->setTooltip ("Open scrollable drawer for all 19 parameters");
        controlsBtn->onClick = [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); };
        addAndMakeVisible (*controlsBtn);

        initBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::init, "Init");
        initBtn->setTooltip ("Reset active bank to default values including 0.0 dB Overall Gain");
        initBtn->onClick = [this] { resetBankToInit(); };
        addAndMakeVisible (*initBtn);

        saveBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::save, "Save");
        saveBtn->setTooltip ("Save all 19 parameters as a user preset");
        saveBtn->onClick = [this] { openOverlay (OverlayKind::savePreset); };
        addAndMakeVisible (*saveBtn);

        deleteBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::del, "Delete");
        deleteBtn->setTooltip ("Delete the currently loaded user preset (factory presets are protected)");
        deleteBtn->onClick = [this]
        {
            if (canDeleteCurrentPreset())
                openOverlay (OverlayKind::deletePreset);
        };
        addAndMakeVisible (*deleteBtn);

        helpBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::help, "Help");
        helpBtn->setTooltip ("Open Mr Spectral Delay guide (F1)");
        helpBtn->onClick = [this] { openOverlay (OverlayKind::helpGuide); };
        addAndMakeVisible (*helpBtn);

        lookBtn = std::make_unique<FooterActionButton> (*this, FooterActionButton::Kind::look, "Look");
        lookBtn->setTooltip ("Choose visual Look across all built-in and custom Looks");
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
        zoomBtn->setTooltip ("Choose plug-in window scale (50% to 200%)");
        zoomBtn->onClick = [this]
        {
            if (zoomBtn != nullptr)
                showZoomMenu (zoomBtn->getScreenBounds().getTopLeft());
        };
        addAndMakeVisible (*zoomBtn);

        resizeGrip = std::make_unique<ResizeGripControl> (*this);
        addAndMakeVisible (*resizeGrip);

        // Owner-contained overlay sits strictly above all children
        overlay = std::make_unique<OwnerOverlay> (*this);
        overlay->setVisible (false);
        addChildComponent (*overlay);

        reloadPresetList();
        studio.addListener (this);
        setSize (baseWidth, baseHeight);
        refresh();
        updateTimerCadence();
    }

    MrSpectralDelayView::~MrSpectralDelayView()
    {
        stopTimer();
        releaseAnalysisSubscription();
        studio.removeListener (this);
    }

    // =========================================================================
    // Token-only theme-adaptive colour helpers (zero hardcoded hex literals)
    // =========================================================================
    juce::Colour MrSpectralDelayView::scopeBgTopColour() const noexcept
    {
        return colour::onContent.interpolatedWith (colour::band4, 0.09f);
    }

    juce::Colour MrSpectralDelayView::scopeBgMidColour() const noexcept
    {
        return colour::onContent.interpolatedWith (colour::band4, 0.045f);
    }

    juce::Colour MrSpectralDelayView::scopeBgBottomColour() const noexcept
    {
        return colour::onContent.interpolatedWith (colour::band4, 0.065f);
    }

    juce::Colour MrSpectralDelayView::scopeAxisTextColour() const noexcept
    {
        return ensureContrastAgainst (colour::pianoWhite.interpolatedWith (colour::band5, 0.14f).darker (0.20f),
                                      scopeBgMidColour(), 5.5);
    }

    juce::Colour MrSpectralDelayView::scopeGridMajorColour() const noexcept
    {
        return scopeBgMidColour().interpolatedWith (colour::pianoWhite, 0.14f);
    }

    juce::Colour MrSpectralDelayView::scopeGridMinorColour() const noexcept
    {
        return scopeBgMidColour().interpolatedWith (colour::pianoWhite, 0.07f);
    }

    juce::Colour MrSpectralDelayView::bandScopeColour (int band) const noexcept
    {
        const auto bg = scopeBgMidColour();
        if (band == 0)
        {
            // Vibrant lime for Low band inside the always-dark scope
            const auto base = colour::meterMid.interpolatedWith (colour::meterLow, 0.30f).withSaturation (0.86f).withBrightness (0.95f);
            return ensureContrastAgainst (base, bg, 7.0);
        }
        if (band == 1)
        {
            // Vibrant mint for Mid band inside the always-dark scope
            const auto base = colour::band5.interpolatedWith (colour::band4, 0.25f).withSaturation (0.72f).withBrightness (0.88f);
            return ensureContrastAgainst (base, bg, 7.0);
        }
        // Warm amber for High band inside the always-dark scope
        const auto base = colour::warning.interpolatedWith (colour::band6, 0.35f).withSaturation (0.74f).withBrightness (0.98f);
        return ensureContrastAgainst (base, bg, 7.0);
    }

    juce::Colour MrSpectralDelayView::bandPanelColour (int band) const noexcept
    {
        const auto base = bandScopeColour (band);
        if (currentLook().dark)
            return ensureContrastAgainst (base, colour::raised, 4.5);
        // Darken cleanly on light panels (e.g. Porcelain) while keeping distinct hue identity
        const auto darkened = base.interpolatedWith (colour::onContent, 0.54f);
        return ensureContrastAgainst (darkened, colour::raised, 4.5);
    }

    juce::Colour MrSpectralDelayView::goldScopeColour() const noexcept
    {
        const auto base = colour::band6.interpolatedWith (colour::pianoWhite, 0.35f);
        return ensureContrastAgainst (base, scopeBgMidColour(), 8.0);
    }

    juce::Colour MrSpectralDelayView::goldLegendColour() const noexcept
    {
        return currentLook().dark ? goldScopeColour() : ensureContrastAgainst (colour::warning, colour::raised, 4.5);
    }

    juce::Colour MrSpectralDelayView::outputTraceColour() const noexcept
    {
        return ensureContrastAgainst (colour::band5.interpolatedWith (colour::pianoWhite, 0.28f), scopeBgMidColour(), 6.0);
    }

    juce::Colour MrSpectralDelayView::inputTraceColour() const noexcept
    {
        return colour::pianoWhite.interpolatedWith (colour::band4, 0.12f);
    }

    juce::Colour MrSpectralDelayView::knobAccentColour (int knobSlot) const noexcept
    {
        const auto& spec = kKnobSlots[static_cast<size_t> (std::clamp (knobSlot, 0, numVisibleKnobs - 1))];
        if (spec.band >= 0)
            return bandPanelColour (spec.band);
        if (spec.freeParam == sd::pLowMidHz)
            return bandPanelColour (0);
        if (spec.freeParam == sd::pMidHighHz)
            return bandPanelColour (1);
        return ensureContrastAgainst (colour::accent, colour::canvas, 4.5);
    }

    juce::Colour MrSpectralDelayView::cardHairlineColour() const noexcept
    {
        return colour::raised.interpolatedWith (colour::text, 0.19f);
    }

    juce::Colour MrSpectralDelayView::cardStrokeColour() const noexcept
    {
        return colour::raised.interpolatedWith (colour::text, 0.27f);
    }

    // =========================================================================
    // Model, Bank, Preset & Automation synchronization
    // =========================================================================
    model::Effect* MrSpectralDelayView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrSpectralDelayView::effect() const { return studio.project().findEffect (effectId); }

    int MrSpectralDelayView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    double MrSpectralDelayView::effectiveBpm() const noexcept
    {
        const double b = studio.project().bpm;
        return (std::isfinite (b) && b >= 20.0 && b <= 300.0) ? b : 120.0;
    }

    void MrSpectralDelayView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* fx = effect())
            fn (*fx);
        studio.changed();
    }

    void MrSpectralDelayView::writeParam (int paramIndex, float value, bool checkpoint)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return;
        const float snapped = static_cast<float> (snapParamValue (paramIndex, static_cast<double> (value)));
        const int ch = channel();

        if (paramIndex == sd::pLowMidHz)
        {
            const float curHi = cachedParams[sd::pMidHighHz];
            const float minHi = std::max (1000.0f, snapped + static_cast<float> (kMinCrossoverGapHz));
            if (curHi < minHi)
            {
                writeParamPair (sd::pLowMidHz, snapped, sd::pMidHighHz, std::clamp (minHi, 1000.0f, 12000.0f), checkpoint);
                return;
            }
        }
        else if (paramIndex == sd::pMidHighHz)
        {
            const float minHi = std::max (1000.0f, cachedParams[sd::pLowMidHz] + static_cast<float> (kMinCrossoverGapHz));
            const float guarded = std::clamp (snapped, minHi, 12000.0f);
            edit ([guarded] (model::Effect& fx) { fx.params[kParamIds[sd::pMidHighHz]] = guarded; }, checkpoint);
            if (checkpoint)
            {
                studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[sd::pMidHighHz], true);
                studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[sd::pMidHighHz], false);
            }
            return;
        }

        edit ([paramIndex, snapped] (model::Effect& fx)
        {
            fx.params[kParamIds[static_cast<size_t> (paramIndex)]] = snapped;
        }, checkpoint);

        if (checkpoint)
        {
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[static_cast<size_t> (paramIndex)], true);
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[static_cast<size_t> (paramIndex)], false);
        }
    }

    void MrSpectralDelayView::writeParamPair (int idxA, float valA, int idxB, float valB, bool checkpoint)
    {
        if (idxA < 0 || idxA >= numParams || idxB < 0 || idxB >= numParams)
            return;
        const float sa = static_cast<float> (snapParamValue (idxA, static_cast<double> (valA)));
        const float sb = static_cast<float> (snapParamValue (idxB, static_cast<double> (valB)));
        const int ch = channel();
        edit ([idxA, sa, idxB, sb] (model::Effect& fx)
        {
            fx.params[kParamIds[static_cast<size_t> (idxA)]] = sa;
            fx.params[kParamIds[static_cast<size_t> (idxB)]] = sb;
        }, checkpoint);

        if (checkpoint)
        {
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[static_cast<size_t> (idxA)], true);
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[static_cast<size_t> (idxB)], true);
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[static_cast<size_t> (idxA)], false);
            studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, kParamIds[static_cast<size_t> (idxB)], false);
        }
    }

    void MrSpectralDelayView::stepParamByKey (int paramIndex, int delta, bool fine)
    {
        if (paramIndex < 0 || paramIndex >= numParams || delta == 0)
            return;
        const auto& sp = sd::specs()[static_cast<size_t> (paramIndex)];
        const double cur = static_cast<double> (cachedParams[static_cast<size_t> (paramIndex)]);
        double step = 1.0;
        if (isDbParam (paramIndex))
            step = fine ? 0.1 : 0.5;
        else if (sp.logarithmic && ! fine)
            step = std::max (1.0, std::round (cur * 0.045));
        const double next = cur + static_cast<double> (delta) * step;
        writeParam (paramIndex, static_cast<float> (next), true);
    }

    void MrSpectralDelayView::toggleActiveBypass()
    {
        setBypassedState (! bypassed);
    }

    void MrSpectralDelayView::setBypassedState (bool shouldBypass)
    {
        edit ([shouldBypass] (model::Effect& fx) { fx.bypassed = shouldBypass; }, true);
    }

    void MrSpectralDelayView::setTempoSyncEnabled (bool enabled)
    {
        writeParam (sd::pSync, enabled ? 1.0f : 0.0f, true);
    }

    bool MrSpectralDelayView::isTempoSyncEnabled() const noexcept
    {
        return cachedParams[sd::pSync] >= 0.5f;
    }

    void MrSpectralDelayView::setTailPolicy (int choiceIndex)
    {
        writeParam (sd::pTailPolicy, static_cast<float> (std::clamp (choiceIndex, 0, 1)), true);
    }

    int MrSpectralDelayView::tailPolicyIndex() const noexcept
    {
        return cachedParams[sd::pTailPolicy] >= 0.5f ? 1 : 0;
    }

    void MrSpectralDelayView::setFreeze (bool on)
    {
        if (freezeActive != on)
        {
            freezeActive = on;
            if (freezeBtn != nullptr)
                freezeBtn->repaint();
            repaint();
        }
    }

    int MrSpectralDelayView::activeParamForKnobSlot (int knobSlot) const noexcept
    {
        const auto& spec = kKnobSlots[static_cast<size_t> (std::clamp (knobSlot, 0, numVisibleKnobs - 1))];
        return isTempoSyncEnabled() ? spec.syncParam : spec.freeParam;
    }

    float MrSpectralDelayView::knobFaceDiameterLogical (int knobSlot) const noexcept
    {
        return kKnobSlots[static_cast<size_t> (std::clamp (knobSlot, 0, numVisibleKnobs - 1))].faceRadius * 2.0f;
    }

    juce::Point<float> MrSpectralDelayView::knobCenterLogical (int knobSlot) const noexcept
    {
        const auto& spec = kKnobSlots[static_cast<size_t> (std::clamp (knobSlot, 0, numVisibleKnobs - 1))];
        return { spec.cx, spec.cy };
    }

    void MrSpectralDelayView::reloadPresetList()
    {
        presetList.clear();

        // Index 0: Init / Default (original native defaults)
        {
            PresetEntry def;
            def.id = "default";
            def.name = "Default";
            def.group = "Default";
            def.description = "Original three-band starting values at unity gain.";
            def.values = defaultParamArray();
            def.isFactory = true;
            def.isInit = true;
            presetList.push_back (std::move (def));
        }

        // All 6 built-in factory presets
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrSpectralDelay))
        {
            PresetEntry entry;
            entry.id = juce::String::fromUTF8 (p.id.c_str());
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.group = juce::String::fromUTF8 (p.group.c_str());
            entry.description = juce::String::fromUTF8 (p.description.c_str());
            const auto vals = dsp::valuesFor (dsp::EffectType::mrSpectralDelay, p);
            for (size_t i = 0; i < entry.values.size() && i < vals.size(); ++i)
                entry.values[i] = vals[i];
            entry.isFactory = true;
            entry.isInit = false;
            presetList.push_back (std::move (entry));
        }

        // User presets (.mseffect) from library
        const auto userList = effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrSpectralDelay);
        for (const auto& up : userList)
        {
            PresetEntry entry;
            entry.id = "user:" + up.name;
            entry.name = up.name;
            entry.group = "User";
            entry.description = up.description.isNotEmpty() ? up.description : "Saved user preset.";
            const auto vals = effectPresets::valuesFor (up);
            for (size_t i = 0; i < entry.values.size() && i < vals.size(); ++i)
                entry.values[i] = vals[i];
            entry.isFactory = false;
            entry.isInit = false;
            entry.file = up.file;
            presetList.push_back (std::move (entry));
        }
    }

    void MrSpectralDelayView::applyPresetAtIndex (int index, bool preserveOverallGain)
    {
        if (presetList.empty())
            return;
        const int wrapped = ((index % static_cast<int> (presetList.size())) + static_cast<int> (presetList.size())) % static_cast<int> (presetList.size());
        const auto& entry = presetList[static_cast<size_t> (wrapped)];
        auto targetVals = entry.values;
        if (preserveOverallGain)
            targetVals[sd::pOutputGainDb] = cachedParams[sd::pOutputGainDb];

        currentPresetIndex = wrapped;
        loadedPresetName = entry.name;
        loadedPresetBaseline = targetVals;
        currentPresetIsUser = ! entry.isFactory;
        currentUserFile = entry.isFactory ? juce::File() : entry.file;

        bankPresetName[static_cast<size_t> (activeBank)] = loadedPresetName;
        bankBaseline[static_cast<size_t> (activeBank)] = loadedPresetBaseline;
        bankPresetIsUser[static_cast<size_t> (activeBank)] = currentPresetIsUser;
        bankParams[static_cast<size_t> (activeBank)] = targetVals;

        edit ([&targetVals] (model::Effect& fx)
        {
            for (size_t i = 0; i < targetVals.size(); ++i)
                fx.params[kParamIds[i]] = targetVals[i];
        }, true);
    }

    void MrSpectralDelayView::matchCurrentPresetFromParams()
    {
        if (currentPresetIndex >= 0 && currentPresetIndex < static_cast<int> (presetList.size()))
        {
            const auto& cur = presetList[static_cast<size_t> (currentPresetIndex)];
            if (cur.name == loadedPresetName
                && paramsMatchArray (cachedParams, loadedPresetBaseline, cur.isFactory && ! cur.isInit))
            {
                return;
            }
        }
        // Check user presets first (exact including outputGainDb), then factory presets (ignoring outputGainDb for non-Init)
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            const auto& p = presetList[i];
            if (! p.isFactory && paramsMatchArray (cachedParams, p.values, false))
            {
                currentPresetIndex = static_cast<int> (i);
                loadedPresetName = p.name;
                loadedPresetBaseline = p.values;
                currentPresetIsUser = true;
                currentUserFile = p.file;
                return;
            }
        }
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            const auto& p = presetList[i];
            if (p.isFactory && paramsMatchArray (cachedParams, p.values, ! p.isInit))
            {
                currentPresetIndex = static_cast<int> (i);
                loadedPresetName = p.name;
                loadedPresetBaseline = cachedParams;
                currentPresetIsUser = false;
                currentUserFile = juce::File();
                return;
            }
        }
    }

    void MrSpectralDelayView::selectBank (int bankIndex)
    {
        const int next = std::clamp (bankIndex, 0, 1);
        if (next == activeBank)
            return;

        bankParams[static_cast<size_t> (activeBank)] = cachedParams;
        bankBaseline[static_cast<size_t> (activeBank)] = loadedPresetBaseline;
        bankPresetName[static_cast<size_t> (activeBank)] = loadedPresetName;
        bankPresetIsUser[static_cast<size_t> (activeBank)] = currentPresetIsUser;
        bankInitialised[static_cast<size_t> (activeBank)] = true;

        activeBank = next;
        if (! bankInitialised[static_cast<size_t> (activeBank)])
        {
            bankParams[static_cast<size_t> (activeBank)] = cachedParams;
            bankBaseline[static_cast<size_t> (activeBank)] = loadedPresetBaseline;
            bankPresetName[static_cast<size_t> (activeBank)] = loadedPresetName;
            bankPresetIsUser[static_cast<size_t> (activeBank)] = currentPresetIsUser;
            bankInitialised[static_cast<size_t> (activeBank)] = true;
        }

        const auto targetVals = bankParams[static_cast<size_t> (activeBank)];
        loadedPresetName = bankPresetName[static_cast<size_t> (activeBank)];
        loadedPresetBaseline = bankBaseline[static_cast<size_t> (activeBank)];
        currentPresetIsUser = bankPresetIsUser[static_cast<size_t> (activeBank)];
        currentUserFile = juce::File();
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            if (presetList[i].name == loadedPresetName && (! presetList[i].isFactory) == currentPresetIsUser)
            {
                currentPresetIndex = static_cast<int> (i);
                currentUserFile = presetList[i].file;
                break;
            }
        }

        edit ([&targetVals] (model::Effect& fx)
        {
            for (size_t i = 0; i < targetVals.size(); ++i)
                fx.params[kParamIds[i]] = targetVals[i];
        }, true);
    }

    void MrSpectralDelayView::copyActiveBankToOther()
    {
        const int other = 1 - activeBank;
        bankParams[static_cast<size_t> (other)] = cachedParams;
        bankBaseline[static_cast<size_t> (other)] = loadedPresetBaseline;
        bankPresetName[static_cast<size_t> (other)] = loadedPresetName;
        bankPresetIsUser[static_cast<size_t> (other)] = currentPresetIsUser;
        bankInitialised[static_cast<size_t> (other)] = true;
        repaint();
    }

    void MrSpectralDelayView::restoreActiveBankToPreset()
    {
        if (currentPresetIndex >= 0 && currentPresetIndex < static_cast<int> (presetList.size()))
        {
            const auto& entry = presetList[static_cast<size_t> (currentPresetIndex)];
            const bool preserveGain = entry.isFactory && ! entry.isInit;
            applyPresetAtIndex (currentPresetIndex, preserveGain);
            return;
        }
        const auto targetVals = loadedPresetBaseline;
        edit ([&targetVals] (model::Effect& fx)
        {
            for (size_t i = 0; i < targetVals.size(); ++i)
                fx.params[kParamIds[i]] = targetVals[i];
        }, true);
    }

    void MrSpectralDelayView::resetBankToInit()
    {
        // Explicit Init always restores native defaults including 0.0 dB Overall Gain
        applyPresetAtIndex (0, false);
    }

    void MrSpectralDelayView::stepPreset (int delta)
    {
        if (presetList.empty())
            return;
        const int base = currentPresetIndex >= 0 ? currentPresetIndex : 0;
        const int count = static_cast<int> (presetList.size());
        const int next = ((base + delta) % count + count) % count;
        const bool preserveGain = presetList[static_cast<size_t> (next)].isFactory && ! presetList[static_cast<size_t> (next)].isInit;
        applyPresetAtIndex (next, preserveGain);
    }

    bool MrSpectralDelayView::applyFactoryPresetById (const std::string& presetId)
    {
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            if (presetList[i].id.toStdString() == presetId)
            {
                const bool preserveGain = presetList[i].isFactory && ! presetList[i].isInit;
                applyPresetAtIndex (static_cast<int> (i), preserveGain);
                return true;
            }
        }
        return false;
    }

    bool MrSpectralDelayView::saveUserPresetDirect (const juce::String& rawName)
    {
        const juce::String name = rawName.trim().substring (0, 24);
        if (name.isEmpty())
            return false;
        for (const auto& entry : presetList)
            if (entry.isFactory && entry.name.equalsIgnoreCase (name))
                return false;

        effectPresets::UserPreset up;
        up.type = dsp::EffectType::mrSpectralDelay;
        up.name = name;
        up.description = "Saved Mr Spectral Delay preset";
        for (size_t i = 0; i < cachedParams.size(); ++i)
            up.params[kParamIds[i]] = cachedParams[i];

        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrSpectralDelay);
        const auto res = effectPresets::save (folder, up);
        if (res.failed())
            return false;

        reloadPresetList();
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            if (! presetList[i].isFactory && presetList[i].name.equalsIgnoreCase (name))
            {
                currentPresetIndex = static_cast<int> (i);
                loadedPresetName = presetList[i].name;
                loadedPresetBaseline = cachedParams;
                currentPresetIsUser = true;
                currentUserFile = presetList[i].file;
                bankPresetName[static_cast<size_t> (activeBank)] = loadedPresetName;
                bankBaseline[static_cast<size_t> (activeBank)] = loadedPresetBaseline;
                bankPresetIsUser[static_cast<size_t> (activeBank)] = true;
                break;
            }
        }
        studio.saveBrowserLibrary();
        refresh();
        return true;
    }

    bool MrSpectralDelayView::deleteCurrentUserPresetDirect()
    {
        if (! canDeleteCurrentPreset())
            return false;
        const juce::File targetFile = currentUserFile;
        if (! targetFile.existsAsFile() || ! targetFile.deleteFile())
            return false;

        currentPresetIsUser = false;
        currentUserFile = juce::File();
        reloadPresetList();
        currentPresetIndex = 0;
        loadedPresetName = "Default";
        loadedPresetBaseline = defaultParamArray();
        bankPresetName[static_cast<size_t> (activeBank)] = loadedPresetName;
        bankBaseline[static_cast<size_t> (activeBank)] = loadedPresetBaseline;
        bankPresetIsUser[static_cast<size_t> (activeBank)] = false;
        studio.saveBrowserLibrary();
        refresh();
        return true;
    }

    std::array<float, MrSpectralDelayView::numParams> MrSpectralDelayView::bankValues (int bankIndex) const noexcept
    {
        const int idx = std::clamp (bankIndex, 0, 1);
        return idx == activeBank ? cachedParams : bankParams[static_cast<size_t> (idx)];
    }

    juce::String MrSpectralDelayView::currentPresetLabel() const
    {
        const bool ignoreGain = (! currentPresetIsUser) && (currentPresetIndex > 0);
        const bool dirty = ! paramsMatchArray (cachedParams, loadedPresetBaseline, ignoreGain);
        return loadedPresetName + (dirty ? " *" : "");
    }

    bool MrSpectralDelayView::canDeleteCurrentPreset() const noexcept
    {
        return currentPresetIsUser && currentUserFile.existsAsFile();
    }

    void MrSpectralDelayView::setControlsDrawerOpen (bool open)
    {
        if (open)
            openOverlay (OverlayKind::controlsDrawer);
        else if (activeOverlay == OverlayKind::controlsDrawer)
            closeOverlay();
    }

    void MrSpectralDelayView::openOverlay (OverlayKind kind, int targetParam)
    {
        if (kind == OverlayKind::none)
        {
            closeOverlay();
            return;
        }
        activeOverlay = kind;
        if (overlay != nullptr)
        {
            overlay->setBounds (getLocalBounds());
            overlay->rebuild (kind, targetParam);
            overlay->setVisible (true);
            overlay->toFront (true);
        }
        if (controlsBtn != nullptr)
            controlsBtn->repaint();
    }

    void MrSpectralDelayView::closeOverlay()
    {
        activeOverlay = OverlayKind::none;
        if (overlay != nullptr)
            overlay->setVisible (false);
        if (controlsBtn != nullptr)
            controlsBtn->repaint();
        repaint();
    }

    juce::Rectangle<int> MrSpectralDelayView::activeOverlayBounds() const noexcept
    {
        if (overlay != nullptr && overlay->isVisible())
            return overlay->cardBounds();
        return {};
    }

    bool MrSpectralDelayView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return false;
        const auto parsed = parseParamText (paramIndex, text);
        if (! parsed.has_value())
            return false;
        writeParam (paramIndex, static_cast<float> (*parsed), true);
        return true;
    }

    void MrSpectralDelayView::beginBandGainDrag (int bandIndex)
    {
        dragBand = std::clamp (bandIndex, 0, numBands - 1);
        dragSplit = -1;
        dragCheckpointed = false;
        dragGestureChannel = channel();
        dragOriginParams = cachedParams;
    }

    void MrSpectralDelayView::updateBandGainDragLogicalY (int bandIndex, float logicalY)
    {
        const int b = std::clamp (bandIndex, 0, numBands - 1);
        const int pIdx = sd::pLowGain + 4 * b;
        if (! dragCheckpointed)
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                      effectId, kParamIds[static_cast<size_t> (pIdx)], true);
            dragCheckpointed = true;
        }
        const float nextDb = static_cast<float> (snapParamValue (pIdx, logicalYToGainDb (logicalY)));
        writeParam (pIdx, nextDb, false);
    }

    void MrSpectralDelayView::endBandGainDrag (bool cancel)
    {
        if (dragBand < 0)
            return;
        const int pIdx = sd::pLowGain + 4 * dragBand;
        if (cancel && dragCheckpointed)
            writeParam (pIdx, dragOriginParams[static_cast<size_t> (pIdx)], false);
        if (dragCheckpointed)
            studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                      effectId, kParamIds[static_cast<size_t> (pIdx)], false);
        dragBand = -1;
        dragCheckpointed = false;
    }

    void MrSpectralDelayView::beginCrossoverDrag (int splitIndex)
    {
        dragSplit = std::clamp (splitIndex, 0, 1);
        dragBand = -1;
        dragCheckpointed = false;
        dragGestureChannel = channel();
        dragOriginParams = cachedParams;
    }

    void MrSpectralDelayView::updateCrossoverDragLogicalX (int splitIndex, float logicalX)
    {
        const int spIdx = std::clamp (splitIndex, 0, 1);
        const int pIdx = spIdx == 0 ? sd::pLowMidHz : sd::pMidHighHz;
        if (! dragCheckpointed)
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                      effectId, kParamIds[static_cast<size_t> (pIdx)], true);
            dragCheckpointed = true;
        }
        const double hz = logicalXToFreq (logicalX);
        writeParam (pIdx, static_cast<float> (hz), false);
    }

    void MrSpectralDelayView::endCrossoverDrag (bool cancel)
    {
        if (dragSplit < 0)
            return;
        const int pIdx = dragSplit == 0 ? sd::pLowMidHz : sd::pMidHighHz;
        if (cancel && dragCheckpointed)
            writeParamPair (sd::pLowMidHz, dragOriginParams[sd::pLowMidHz],
                            sd::pMidHighHz, dragOriginParams[sd::pMidHighHz], false);
        if (dragCheckpointed)
            studio.automationGesture (model::AutomationTarget::effectParam, dragGestureChannel,
                                      effectId, kParamIds[static_cast<size_t> (pIdx)], false);
        dragSplit = -1;
        dragCheckpointed = false;
    }

    void MrSpectralDelayView::doubleClickKnobForTest (int knobSlot)
    {
        const int pIdx = activeParamForKnobSlot (knobSlot);
        writeParam (pIdx, sd::specs()[static_cast<size_t> (pIdx)].defaultValue, true);
    }

    void MrSpectralDelayView::applyLookSelection (const std::string& lookId)
    {
        if (auto* tm = ThemeManager::globalInstance())
            (void) tm->applyConfirmedLook (lookId, true);
        else
            ui::applyLook (juce::String (lookId));
        sendLookAndFeelChange();
        repaint();
    }

    void MrSpectralDelayView::showZoomMenu (juce::Point<int> screenPos)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        const std::array<int, 7> pcts {{ 50, 75, 100, 125, 150, 175, 200 }};
        for (int p : pcts)
        {
            const float sc = static_cast<float> (p) / 100.0f;
            menu.addItem (p, juce::String (p) + "%", true, std::abs (cur - sc) < 0.03f);
        }
        menu.addSeparator();
        menu.addItem (901, "Save " + juce::String (juce::roundToInt (cur * 100.0f)) + "% as default");
        menu.addItem (902, "Reset default scale (100%)");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrSpectralDelayView> (this)] (int id)
                            {
                                if (safe == nullptr || id == 0)
                                    return;
                                if (id >= 50 && id <= 200)
                                {
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (static_cast<float> (id) / 100.0f);
                                }
                                else if (id == 901)
                                {
                                    saveDefaultScale (safe->currentScale());
                                }
                                else if (id == 902)
                                {
                                    resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (defaultScale);
                                }
                            });
    }

    // =========================================================================
    // Live analysis polling, reduced motion & refresh
    // =========================================================================
    void MrSpectralDelayView::setReducedMotionOverride (std::optional<bool> state)
    {
        reducedMotionOverride = state;
        updateTimerCadence();
    }

    bool MrSpectralDelayView::isReducedMotionActive() const noexcept
    {
        return reducedMotionOverride.value_or (setup::reducedMotionEnabled());
    }

    void MrSpectralDelayView::feedAnalysisBuffersForTest (const float* preL, const float* preR,
                                                          const float* postL, const float* postR,
                                                          int numSamples, double sampleRate,
                                                          const std::array<float, numBands>& bandEnergy)
    {
        usingTestSpectrum = true;
        auto next = analyzeStereoBuffers (preL, preR, postL, postR, numSamples, sampleRate, bandEnergy);
        livePeakDb = std::max (next.peakDbL, next.peakDbR);
        if (! freezeActive)
            currentSpectrum = next;
        repaint();
    }

    void MrSpectralDelayView::clearAnalysisForTest()
    {
        usingTestSpectrum = false;
        currentSpectrum = SpectrumFrame {};
        livePeakDb = -140.0f;
        repaint();
    }

    void MrSpectralDelayView::triggerTimerTickForTest() { timerCallback(); }

    void MrSpectralDelayView::projectChanged() { refresh(); }

    void MrSpectralDelayView::libraryChanged()
    {
        reloadPresetList();
        matchCurrentPresetFromParams();
        if (overlay != nullptr && overlay->isVisible() && activeOverlay == OverlayKind::presetPicker)
            overlay->populatePresetChoices();
        repaint();
    }

    void MrSpectralDelayView::refresh()
    {
        const auto& sp = sd::specs();
        if (const auto* fx = effect())
        {
            bypassed = fx->bypassed;
            for (size_t i = 0; i < cachedParams.size(); ++i)
            {
                const auto it = fx->params.find (kParamIds[i]);
                cachedParams[i] = (it != fx->params.end())
                                      ? std::clamp (it->second, sp[i].min, sp[i].max)
                                      : sp[i].defaultValue;
            }
            // Keep crossover guard coherent even if external automation nudged lowMidHz
            if (cachedParams[sd::pMidHighHz] < cachedParams[sd::pLowMidHz] + static_cast<float> (kMinCrossoverGapHz))
                cachedParams[sd::pMidHighHz] = std::clamp (cachedParams[sd::pLowMidHz] + static_cast<float> (kMinCrossoverGapHz), 1000.0f, 12000.0f);
        }

        if (! bankInitialised[static_cast<size_t> (activeBank)])
        {
            bankParams[static_cast<size_t> (activeBank)] = cachedParams;
            bankBaseline[static_cast<size_t> (activeBank)] = cachedParams;
            bankInitialised[static_cast<size_t> (activeBank)] = true;
            matchCurrentPresetFromParams();
            bankPresetName[static_cast<size_t> (activeBank)] = loadedPresetName;
            bankBaseline[static_cast<size_t> (activeBank)] = loadedPresetBaseline;
            bankPresetIsUser[static_cast<size_t> (activeBank)] = currentPresetIsUser;
        }
        else
        {
            bankParams[static_cast<size_t> (activeBank)] = cachedParams;
            matchCurrentPresetFromParams();
        }

        if (deleteBtn != nullptr)
            deleteBtn->setEnabled (canDeleteCurrentPreset());
        if (undoBtn != nullptr)
            undoBtn->setEnabled (studio.canUndo());
        if (redoBtn != nullptr)
            redoBtn->setEnabled (studio.canRedo());
        if (copyBankBtn != nullptr)
            copyBankBtn->setTooltip (activeBank == 0 ? "Copy Bank A to Bank B" : "Copy Bank B to Bank A");

        for (int j = 0; j < numVisibleKnobs; ++j)
        {
            if (dials[static_cast<size_t> (j)] != nullptr)
                dials[static_cast<size_t> (j)]->refreshAccessibility();
            if (readouts[static_cast<size_t> (j)] != nullptr)
                readouts[static_cast<size_t> (j)]->refreshAccessibility();
        }
        for (int k = 0; k < 2; ++k)
            if (crossoverHandles[static_cast<size_t> (k)] != nullptr)
                crossoverHandles[static_cast<size_t> (k)]->refreshAccessibility();
        for (int k = 0; k < numBands; ++k)
            if (bandHandles[static_cast<size_t> (k)] != nullptr)
                bandHandles[static_cast<size_t> (k)]->refreshAccessibility();

        if (overlay != nullptr && overlay->isVisible() && activeOverlay == OverlayKind::controlsDrawer)
            overlay->syncSliders();

        syncAnalysisSubscription();
        updateInteractivePlotHandles();
        repaint();
    }

    void MrSpectralDelayView::syncAnalysisSubscription()
    {
        const dsp::Effect* liveFx = isShowing() ? studio.player().builtInEffect (effectId) : nullptr;
        if (liveFx == subscribedEffect)
            return;
        releaseAnalysisSubscription();
        if (liveFx != nullptr && liveFx->type() == dsp::EffectType::mrSpectralDelay)
        {
            sd::addAnalysisSubscriber (*liveFx);
            subscribedEffect = liveFx;
            lastTapWritePos = 0;
            lastTapGeneration = 0;
        }
    }

    void MrSpectralDelayView::releaseAnalysisSubscription()
    {
        if (subscribedEffect != nullptr)
        {
            sd::removeAnalysisSubscriber (*subscribedEffect);
            subscribedEffect = nullptr;
        }
    }

    void MrSpectralDelayView::pollLiveAnalysis()
    {
        if (usingTestSpectrum)
            return;
        syncAnalysisSubscription();
        if (bypassed || subscribedEffect == nullptr || tapSnapshot == nullptr)
        {
            if (currentSpectrum.valid && ! freezeActive)
            {
                currentSpectrum = SpectrumFrame {};
                livePeakDb = -140.0f;
                repaint();
            }
            return;
        }

        if (sd::readAnalysisSnapshot (*subscribedEffect, *tapSnapshot, lastTapWritePos, true))
        {
            lastTapWritePos = tapSnapshot->writePosition;
            lastTapGeneration = tapSnapshot->generation;
            const float peakLin = std::max (tapSnapshot->peakL, tapSnapshot->peakR);
            livePeakDb = linearToDbfs (peakLin);
            if (! freezeActive)
            {
                currentSpectrum = analyzeStereoBuffers (tapSnapshot->preL.data(),
                                                        tapSnapshot->preR.data(),
                                                        tapSnapshot->postL.data(),
                                                        tapSnapshot->postR.data(),
                                                        sd::analysisFftSize,
                                                        tapSnapshot->sampleRate,
                                                        tapSnapshot->bandEnergy);
            }
            repaint();
        }
    }

    void MrSpectralDelayView::timerCallback()
    {
        if (! isShowing())
        {
            stopTimer();
            releaseAnalysisSubscription();
            return;
        }
        pollLiveAnalysis();
    }

    void MrSpectralDelayView::updateTimerCadence()
    {
        if (! isShowing())
        {
            stopTimer();
            releaseAnalysisSubscription();
            return;
        }
        syncAnalysisSubscription();
        startTimerHz (isReducedMotionActive() ? 5 : 18);
    }

    void MrSpectralDelayView::visibilityChanged() { updateTimerCadence(); }
    void MrSpectralDelayView::parentHierarchyChanged() { updateTimerCadence(); }
    void MrSpectralDelayView::lookAndFeelChanged() { repaint(); }

    // =========================================================================
    // Layout & geometry mapping
    // =========================================================================
    MrSpectralDelayView::ViewTransform MrSpectralDelayView::computeTransform() const noexcept
    {
        ViewTransform vt;
        const float w = static_cast<float> (std::max (1, getWidth()));
        const float h = static_cast<float> (std::max (1, getHeight()));
        vt.s = std::min (w / static_cast<float> (baseWidth), h / static_cast<float> (baseHeight));
        vt.ox = (w - static_cast<float> (baseWidth) * vt.s) * 0.5f;
        vt.oy = (h - static_cast<float> (baseHeight) * vt.s) * 0.5f;
        return vt;
    }

    juce::Rectangle<int> MrSpectralDelayView::echoPlotRectPixels() const noexcept
    {
        return computeTransform().rect (kEchoLeft, kEchoTop, kEchoWidth, kEchoBottom - kEchoTop);
    }

    juce::Rectangle<int> MrSpectralDelayView::spectrumPlotRectPixels() const noexcept
    {
        return computeTransform().rect (kSpecLeft, kSpecTop, kSpecWidth, kSpecHeight);
    }

    juce::Rectangle<int> MrSpectralDelayView::bandCardBoundsPixels (int bandIndex) const noexcept
    {
        const int k = std::clamp (bandIndex, 0, numBands - 1);
        return computeTransform().rect (12.0f + 315.0f * static_cast<float> (k), 310.0f, 306.0f, 150.0f);
    }

    juce::Rectangle<int> MrSpectralDelayView::knobBoundsPixels (int knobSlot) const noexcept
    {
        const auto& d = dials[static_cast<size_t> (std::clamp (knobSlot, 0, numVisibleKnobs - 1))];
        return d != nullptr ? d->getBounds() : juce::Rectangle<int>();
    }

    juce::Rectangle<int> MrSpectralDelayView::readoutBoundsPixels (int knobSlot) const noexcept
    {
        const auto& r = readouts[static_cast<size_t> (std::clamp (knobSlot, 0, numVisibleKnobs - 1))];
        return r != nullptr ? r->getBounds() : juce::Rectangle<int>();
    }

    juce::Rectangle<int> MrSpectralDelayView::handleBoundsPixels (int bandIndex) const noexcept
    {
        const auto& h = bandHandles[static_cast<size_t> (std::clamp (bandIndex, 0, numBands - 1))];
        return h != nullptr ? h->getBounds() : juce::Rectangle<int>();
    }

    juce::Rectangle<int> MrSpectralDelayView::crossoverGuideBoundsPixels (int splitIndex) const noexcept
    {
        const auto& h = crossoverHandles[static_cast<size_t> (std::clamp (splitIndex, 0, 1))];
        return h != nullptr ? h->getBounds() : juce::Rectangle<int>();
    }

    void MrSpectralDelayView::updateInteractivePlotHandles()
    {
        const auto vt = computeTransform();
        for (int k = 0; k < 2; ++k)
        {
            if (crossoverHandles[static_cast<size_t> (k)] == nullptr)
                continue;
            const float x = freqToLogicalX (cachedParams[static_cast<size_t> (k)]);
            crossoverHandles[static_cast<size_t> (k)]->setBounds (vt.rect (x - 8.5f, kSpecTop, 17.0f, kSpecHeight));
        }
        for (int k = 0; k < numBands; ++k)
        {
            if (bandHandles[static_cast<size_t> (k)] == nullptr)
                continue;
            const float x = bandHandleLogicalX (k, cachedParams[sd::pLowMidHz], cachedParams[sd::pMidHighHz]);
            const float y = gainDbToLogicalY (cachedParams[static_cast<size_t> (sd::pLowGain + 4 * k)]);
            bandHandles[static_cast<size_t> (k)]->setBounds (vt.rect (x - 14.0f, y - 14.0f, 28.0f, 28.0f));
        }
    }

    void MrSpectralDelayView::resized()
    {
        const auto vt = computeTransform();
        constexpr float hs = 1.11628f; // matches exact header 860 -> 960 scale

        // Header controls (y = 11.2, h = 36.8)
        identityBtn->setBounds (vt.rect (11.0f * hs, 9.0f * hs, 200.0f * hs, 35.0f * hs));
        prevPresetBtn->setBounds (vt.rect (216.0f * hs, 10.0f * hs, 34.0f * hs, 33.0f * hs));
        presetSelectorBtn->setBounds (vt.rect (250.0f * hs, 10.0f * hs, 215.0f * hs, 33.0f * hs));
        nextPresetBtn->setBounds (vt.rect (465.0f * hs, 10.0f * hs, 34.0f * hs, 33.0f * hs));
        restoreBtn->setBounds (vt.rect (506.0f * hs, 10.0f * hs, 34.0f * hs, 33.0f * hs));
        bankToggle->setBounds (vt.rect (561.0f * hs, 10.0f * hs, 72.0f * hs, 33.0f * hs));
        copyBankBtn->setBounds (vt.rect (640.0f * hs, 10.0f * hs, 65.0f * hs, 33.0f * hs));
        activeSwitch->setBounds (vt.rect (722.0f * hs, 10.0f * hs, 126.0f * hs, 33.0f * hs));

        // Analyzer top toolbar (y = 78, h = 27)
        syncBtn->setBounds (vt.rect (23.0f, 78.0f, 109.0f, 27.0f));
        tailBtn->setBounds (vt.rect (274.0f, 78.0f, 139.0f, 27.0f));
        freezeBtn->setBounds (vt.rect (852.0f, 78.0f, 84.0f, 27.0f));

        // Spectrum handles & crossover dividers
        updateInteractivePlotHandles();

        // 14 rotary dials + 14 readout pills
        for (int j = 0; j < numVisibleKnobs; ++j)
        {
            const auto& spec = kKnobSlots[static_cast<size_t> (j)];
            const float boxR = spec.isMaster ? 65.0f : (spec.faceRadius + 14.0f);
            dials[static_cast<size_t> (j)]->setBounds (vt.rect (spec.cx - boxR, spec.cy - boxR, boxR * 2.0f, boxR * 2.0f));
            readouts[static_cast<size_t> (j)]->setBounds (vt.rect (spec.cx - spec.readoutW * 0.5f, spec.readoutY, spec.readoutW, spec.readoutH));
        }

        // Footer controls (y = 646..674)
        controlsBtn->setBounds (vt.rect (12.0f, 648.0f, 118.0f, 25.0f));
        initBtn->setBounds (vt.rect (135.0f, 648.0f, 44.0f, 25.0f));
        saveBtn->setBounds (vt.rect (182.0f, 648.0f, 62.0f, 25.0f));
        deleteBtn->setBounds (vt.rect (246.0f, 648.0f, 58.0f, 25.0f));
        helpBtn->setBounds (vt.rect (314.0f, 648.0f, 72.0f, 25.0f));
        lookBtn->setBounds (vt.rect (392.0f, 648.0f, 172.0f, 25.0f));
        undoBtn->setBounds (vt.rect (572.0f, 646.0f, 36.0f, 29.0f));
        redoBtn->setBounds (vt.rect (610.0f, 646.0f, 36.0f, 29.0f));
        zoomBtn->setBounds (vt.rect (810.0f, 648.0f, 96.0f, 25.0f));
        resizeGrip->setBounds (vt.rect (912.0f, 644.0f, 40.0f, 32.0f));

        if (overlay != nullptr)
            overlay->setBounds (getLocalBounds());
    }

    // =========================================================================
    // Hover probes & keyboard shortcuts
    // =========================================================================
    void MrSpectralDelayView::setHoverLogicalPointForTest (std::optional<juce::Point<float>> pt)
    {
        if (! pt.has_value())
        {
            hoverVisible = false;
            hoverText.clear();
            repaint();
            return;
        }
        updateHoverAtLogical (*pt);
    }

    juce::String MrSpectralDelayView::hoverProbeText() const { return hoverText; }

    void MrSpectralDelayView::updateHoverAtLogical (juce::Point<float> pt)
    {
        const juce::Rectangle<float> echoArea (kEchoLeft - 2.0f, kEchoTop - 3.0f, kEchoWidth + 6.0f, kEchoBottom - kEchoTop + 6.0f);
        const juce::Rectangle<float> specArea (kSpecLeft, kSpecTop, kSpecWidth, kSpecHeight);

        if (echoArea.contains (pt))
        {
            const double bpm = effectiveBpm();
            const double span = computeEchoSpanMs (cachedParams, bpm);
            const double ms = std::clamp ((static_cast<double> (pt.x) - static_cast<double> (kEchoLeft)) / static_cast<double> (kEchoWidth) * span, 0.0, span);
            const auto taps = computePredictedEchoes (cachedParams, bpm);
            double bestDist = std::numeric_limits<double>::infinity();
            const EchoTap* bestTap = nullptr;
            for (const auto& t : taps)
            {
                const double dist = std::abs (t.timeMs - ms);
                if (dist < bestDist)
                {
                    bestDist = dist;
                    bestTap = &t;
                }
            }
            hoverVisible = true;
            hoverIsEcho = true;
            hoverLogicalPt = pt;
            if (bestTap != nullptr)
            {
                const double relDb = 20.0 * std::log10 (std::max (bestTap->amp, 1.0e-6));
                hoverText = juce::String (kBandNames[static_cast<size_t> (bestTap->band)])
                          + " " + utf8Middot() + " Repeat " + juce::String (bestTap->repeat)
                          + " " + utf8Middot() + " " + juce::String (juce::roundToInt (bestTap->timeMs)) + " ms"
                          + " " + utf8Middot() + " " + formatSignedDb (relDb);
            }
            else
            {
                hoverText = "No repeats";
            }
            repaint();
            return;
        }

        if (specArea.contains (pt))
        {
            const double f = logicalXToFreq (pt.x);
            const float normX = std::clamp ((pt.x - kSpecLeft) / kSpecWidth, 0.0f, 1.0f);
            const int idx = std::clamp (juce::roundToInt (normX * static_cast<float> (spectrumPoints - 1)), 0, spectrumPoints - 1);
            const float inDb = currentSpectrum.valid ? currentSpectrum.preDb[static_cast<size_t> (idx)] : -140.0f;
            const float outDb = currentSpectrum.valid ? currentSpectrum.postDb[static_cast<size_t> (idx)] : -140.0f;
            hoverVisible = true;
            hoverIsEcho = false;
            hoverLogicalPt = pt;
            hoverText = formatFrequency (f)
                      + " " + utf8Middot() + " In " + formatPeakDb (inDb)
                      + " " + utf8Middot() + " Out " + formatPeakDb (outDb);
            repaint();
            return;
        }

        if (hoverVisible)
        {
            hoverVisible = false;
            hoverText.clear();
            repaint();
        }
    }

    void MrSpectralDelayView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
        {
            showZoomMenu (e.getScreenPosition());
            return;
        }
        grabKeyboardFocus();
    }

    void MrSpectralDelayView::mouseMove (const juce::MouseEvent& e)
    {
        const auto vt = computeTransform();
        updateHoverAtLogical ({ vt.lx (e.position.x), vt.ly (e.position.y) });
    }

    void MrSpectralDelayView::mouseExit (const juce::MouseEvent&)
    {
        if (hoverVisible)
        {
            hoverVisible = false;
            hoverText.clear();
            repaint();
        }
    }

    bool MrSpectralDelayView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey && activeOverlay != OverlayKind::none)
        {
            closeOverlay();
            return true;
        }
        if (k == juce::KeyPress::F1Key)
        {
            openOverlay (OverlayKind::helpGuide);
            return true;
        }
        if (k.getModifiers().isCommandDown())
        {
            const auto ch = juce::CharacterFunctions::toLowerCase (k.getTextCharacter());
            if (ch == 'z')
            {
                if (k.getModifiers().isShiftDown())
                    studio.redo();
                else
                    studio.undo();
                return true;
            }
            if (ch == 'y')
            {
                studio.redo();
                return true;
            }
        }
        return false;
    }

    // =========================================================================
    // Painting
    // =========================================================================
    void MrSpectralDelayView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const auto vt = computeTransform();

        paintChassisAndHeader (g, vt);
        paintAnalyzerPanel (g, vt);
        paintBandCards (g, vt);
        paintBottomPanel (g, vt);
        paintFooter (g, vt);
    }

    void MrSpectralDelayView::paintOverChildren (juce::Graphics& g)
    {
        if (hoverVisible && activeOverlay == OverlayKind::none)
            paintHoverProbe (g, computeTransform());
    }

    void MrSpectralDelayView::paintChassisAndHeader (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        constexpr float hs = 1.11628f;
        const bool small = s < 0.70f;

        // Outer frame
        const auto frame = vt.rectF (1.0f, 1.0f, 958.0f, 678.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (frame, 14.0f * s);
        g.setColour (cardStrokeColour());
        g.drawRoundedRectangle (frame, 14.0f * s, std::max (1.0f, 1.2f * s));

        // Header surface & hairline
        g.setColour (colour::raised);
        g.fillRoundedRectangle (vt.rectF (2.0f, 2.0f, 956.0f, 55.0f), 12.0f * s);
        g.fillRect (vt.rectF (2.0f, 42.0f, 956.0f, 15.0f));
        g.setColour (cardHairlineColour());
        g.drawLine (vt.px (3.0f), vt.py (58.0f), vt.px (957.0f), vt.py (58.0f), std::max (0.8f, 1.0f * s));

        // Identity badge + waveform icon
        const auto badge = vt.rectF (13.0f * hs, 10.0f * hs, 33.0f * hs, 33.0f * hs);
        g.setColour (colour::raised.interpolatedWith (colour::accent, 0.11f));
        g.fillRoundedRectangle (badge, 8.9f * s);
        g.setColour (colour::raised.interpolatedWith (colour::accent, 0.34f));
        g.drawRoundedRectangle (badge, 8.9f * s, 1.0f);
        const float ic = std::clamp (24.5f * s, 12.0f, 48.0f);
        tabler::draw (g, tabler::Icon::waveform, badge.withSizeKeepingCentre (ic, ic), colour::accent, 1.85f);

        // Title & subtitle
        const float titleX = vt.px (55.0f * hs);
        const float titleW = vt.px (210.0f * hs) - titleX;
        g.setColour (colour::text);
        g.setFont (font (std::clamp ((small ? 22.0f : 18.8f) * s, 11.0f, 38.0f), Weight::semibold));
        g.drawText ("Mr Spectral Delay",
                    juce::Rectangle<float> (titleX, vt.py (small ? 14.0f : 10.0f), titleW, (small ? 32.0f : 22.0f) * s),
                    juce::Justification::centredLeft, true);
        if (! small)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.1f * s, 8.0f, 22.0f), Weight::medium));
            g.drawText ("Three-band stereo delay",
                        juce::Rectangle<float> (titleX, vt.py (31.0f), titleW, 16.0f * s),
                        juce::Justification::centredLeft, true);
        }

        // Preset capsule outer chrome & internal dividers
        const auto presetBox = vt.rectF (216.0f * hs, 10.0f * hs, 283.0f * hs, 33.0f * hs);
        g.setColour (colour::control);
        g.fillRoundedRectangle (presetBox, 7.8f * s);
        g.setColour (cardStrokeColour());
        g.drawRoundedRectangle (presetBox, 7.8f * s, 1.0f);
        g.setColour (cardHairlineColour());
        g.drawLine (vt.px (250.0f * hs), vt.py (15.0f * hs), vt.px (250.0f * hs), vt.py (38.0f * hs), 1.0f);
        g.drawLine (vt.px (465.0f * hs), vt.py (15.0f * hs), vt.px (465.0f * hs), vt.py (38.0f * hs), 1.0f);

        // Header vertical separators
        g.drawLine (vt.px (550.0f * hs), vt.py (13.0f * hs), vt.px (550.0f * hs), vt.py (40.0f * hs), 1.0f);
        g.drawLine (vt.px (716.0f * hs), vt.py (13.0f * hs), vt.px (716.0f * hs), vt.py (40.0f * hs), 1.0f);
    }

    void MrSpectralDelayView::paintAnalyzerPanel (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;

        // Outer card
        const auto card = vt.rectF (12.0f, 68.0f, 936.0f, 232.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (card, 10.0f * s, 1.0f);

        // Host BPM pill (x = 139, y = 78, w = 90, h = 27)
        const auto bpmPill = vt.rectF (139.0f, 78.0f, 90.0f, 27.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (bpmPill, 6.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (bpmPill, 6.0f * s, 1.0f);
        g.setColour (isTempoSyncEnabled() && ! bypassed ? ensureContrastAgainst (colour::accent, colour::canvas, 4.5) : colour::textDim);
        g.setFont (font (std::clamp (12.0f * s, 8.5f, 24.0f), Weight::semibold));
        g.drawText (juce::String (juce::roundToInt (effectiveBpm())) + " BPM", bpmPill, juce::Justification::centred, false);

        // "Tail" label next to Tail Policy selector
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (12.0f * s, 8.5f, 24.0f), Weight::medium));
        g.drawText ("Tail", vt.rectF (242.0f, 78.0f, 28.0f, 27.0f), juce::Justification::centredLeft, false);

        // Trace legend (compact / omitted at very narrow scale < 0.62 before shrinking knobs)
        if (s >= 0.62f)
        {
            const float ly = vt.py (91.0f);
            const float fSz = std::clamp (11.5f * s, 8.5f, 22.0f);
            g.setFont (font (fSz, Weight::medium));

            // Dashed Input line
            g.setColour (colour::textDim);
            const float x0 = vt.px (594.0f);
            const float x1 = vt.px (611.0f);
            for (float x = x0; x < x1; x += std::max (3.0f, 5.0f * s))
                g.drawLine (x, ly, std::min (x1, x + std::max (1.5f, 2.2f * s)), ly, std::max (1.0f, 1.2f * s));
            g.drawText ("Input", vt.rectF (618.0f, 80.0f, 48.0f, 22.0f), juce::Justification::centredLeft, false);

            // Solid Output mint line
            g.setColour (colour::success);
            g.drawLine (vt.px (672.0f), ly, vt.px (689.0f), ly, std::max (1.3f, 1.6f * s));
            g.setColour (colour::textDim);
            g.drawText ("Output", vt.rectF (696.0f, 80.0f, 56.0f, 22.0f), juce::Justification::centredLeft, false);

            // Solid Gain gold line
            g.setColour (goldLegendColour());
            g.drawLine (vt.px (761.0f), ly, vt.px (778.0f), ly, std::max (1.5f, 1.9f * s));
            g.setColour (colour::textDim);
            g.drawText ("Gain", vt.rectF (785.0f, 80.0f, 52.0f, 22.0f), juce::Justification::centredLeft, false);
        }

        // Always-dark display well (x = 22, y = 114, w = 916, h = 176)
        const auto well = vt.rectF (22.0f, 114.0f, 916.0f, 176.0f);
        {
            juce::ColourGradient bg (scopeBgTopColour(), well.getX(), well.getY(),
                                     scopeBgBottomColour(), well.getX(), well.getBottom(), false);
            bg.addColour (0.5, scopeBgMidColour());
            g.setGradientFill (bg);
            g.fillRoundedRectangle (well, 7.0f * s);
            g.setColour (cardHairlineColour());
            g.drawRoundedRectangle (well, 7.0f * s, 1.0f);
        }

        // Vertical divider between ECHOES and SPECTRUM
        g.setColour (scopeGridMajorColour());
        g.drawLine (vt.px (367.0f), vt.py (125.0f), vt.px (367.0f), vt.py (279.0f), std::max (0.8f, 1.0f * s));

        paintEchoTimeline (g, vt);
        paintSpectrumPlot (g, vt);
    }

    void MrSpectralDelayView::paintEchoTimeline (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        const auto axisCol = scopeAxisTextColour();
        const double bpm = effectiveBpm();
        const double span = computeEchoSpanMs (cachedParams, bpm);

        // Header tags
        g.setColour (axisCol);
        g.setFont (font (std::clamp (10.7f * s, 7.5f, 20.0f), Weight::semibold));
        g.drawText ("ECHOES", vt.rectF (39.0f, 124.0f, 90.0f, 18.0f), juce::Justification::centredLeft, false);
        g.setFont (font (std::clamp (11.1f * s, 7.5f, 20.0f), Weight::medium));
        g.drawText ("Time / ms", vt.rectF (255.0f, 124.0f, 90.0f, 18.0f), juce::Justification::centredRight, false);

        // Vertical time grid & tick labels
        g.setFont (font (std::clamp (10.4f * s, 7.5f, 19.0f), Weight::medium));
        for (int j = 0; j <= 4; ++j)
        {
            const float lx = kEchoLeft + static_cast<float> (j) * (kEchoWidth * 0.25f);
            g.setColour (scopeGridMinorColour());
            g.drawLine (vt.px (lx), vt.py (kEchoTop), vt.px (lx), vt.py (kEchoBottom), std::max (0.6f, 0.8f * s));
            g.setColour (axisCol);
            const int tickMs = juce::roundToInt (static_cast<double> (j) * span * 0.25);
            g.drawText (juce::String (tickMs), vt.rectF (lx - 24.0f, 267.0f, 48.0f, 16.0f), juce::Justification::centred, false);
        }

        // Center baseline
        g.setColour (axisCol.withAlpha (0.45f));
        g.drawLine (vt.px (kEchoLeft), vt.py (kEchoMidY), vt.px (kEchoLeft + kEchoWidth), vt.py (kEchoMidY), std::max (0.9f, 1.1f * s));

        // Predicted repeat stems
        const auto taps = computePredictedEchoes (cachedParams, bpm);
        float lastX = -100.0f;
        const bool pulseAllowed = ! bypassed && ! freezeActive && ! isReducedMotionActive() && currentSpectrum.valid;

        for (size_t i = 0; i < taps.size(); ++i)
        {
            const auto& tap = taps[i];
            float lx = tap.logicalX;
            if (lx - lastX < 3.0f)
                lx += 1.35f;
            if (lx > 353.0f)
                continue;
            lastX = lx;

            const double ms = bandDelayMs (cachedParams, tap.band, bpm);
            const float h = static_cast<float> (std::clamp (40.0 * std::pow (tap.amp, 0.55), 2.0, 53.0));
            const float sign = (i % 2 == 0) ? -1.0f : 1.0f;
            const float w = static_cast<float> (std::clamp ((static_cast<double> (kEchoWidth) * ms / span) * 0.23, 1.2, 4.4));
            const float endY = kEchoMidY + sign * h;
            const float op = bypassed ? 0.32f : static_cast<float> (std::min (1.0, 0.44 + 0.54 * std::pow (tap.amp, 0.30)));
            const juce::Colour col = bandScopeColour (tap.band);

            const float px = vt.px (lx);
            const float py0 = vt.py (kEchoMidY);
            const float py1 = vt.py (endY);

            // Soft halo + crisp rounded stem
            g.setColour (col.withAlpha (0.075f));
            g.drawLine (px, py0, px, py1, (w + 4.0f) * s);
            g.setColour (col.withAlpha (op));
            g.drawLine (px, py0, px, py1, w * s);

            if (tap.repeat == 1)
            {
                if (pulseAllowed && currentSpectrum.bandEnergy[static_cast<size_t> (tap.band)] > 1.0e-3f)
                {
                    const float pr = (3.0f + std::min (5.5f, currentSpectrum.bandEnergy[static_cast<size_t> (tap.band)] * 24.0f)) * s;
                    g.setColour (col.withAlpha (0.55f));
                    g.drawEllipse (px - pr, py1 - pr, pr * 2.0f, pr * 2.0f, std::max (0.6f, 0.75f * s));
                }
                const float dotR = 2.5f * s;
                g.setColour (col.withAlpha (bypassed ? 0.45f : 1.0f));
                g.fillEllipse (px - dotR, py1 - dotR, dotR * 2.0f, dotR * 2.0f);

                const float stub = static_cast<float> (std::clamp (12.0 * std::pow (tap.amp, 0.5), 4.0, 14.0));
                g.setColour (col.withAlpha (bypassed ? 0.25f : 0.50f));
                g.drawLine (px, vt.py (kEchoMidY - sign * 3.0f), px, vt.py (kEchoMidY - sign * stub), std::max (1.0f, 1.7f * s));
            }
        }

        // Dry reference marker at t = 0
        g.setColour (colour::pianoWhite.withAlpha (0.82f));
        g.drawLine (vt.px (kEchoLeft), vt.py (kEchoMidY - 32.0f), vt.px (kEchoLeft), vt.py (kEchoMidY + 32.0f), std::max (1.5f, 2.3f * s));
        const float dryR = 2.5f * s;
        g.setColour (colour::pianoWhite);
        g.fillEllipse (vt.px (kEchoLeft) - dryR, vt.py (kEchoMidY) - dryR, dryR * 2.0f, dryR * 2.0f);
    }

    void MrSpectralDelayView::paintSpectrumPlot (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        const auto axisCol = scopeAxisTextColour();
        const auto clipRect = vt.rectF (kSpecLeft, kSpecTop, kSpecWidth, kSpecHeight);

        // Log frequency vertical grid & labels
        static constexpr std::array<int, 31> gridFreqs {{
            20, 30, 40, 50, 60, 70, 80, 90, 100, 150, 200, 300, 400, 500, 600, 700, 800, 900,
            1000, 1500, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 15000, 20000
        }};
        auto isMajorFreq = [] (int f) noexcept -> bool
        {
            return f == 20 || f == 50 || f == 100 || f == 200 || f == 500
                || f == 1000 || f == 2000 || f == 5000 || f == 10000 || f == 20000;
        };

        g.setFont (font (std::clamp (10.6f * s, 7.5f, 20.0f), Weight::medium));
        for (int f : gridFreqs)
        {
            const float lx = freqToLogicalX (static_cast<double> (f));
            const bool major = isMajorFreq (f);
            g.setColour (major ? scopeGridMajorColour() : scopeGridMinorColour());
            g.drawLine (vt.px (lx), vt.py (kSpecTop), vt.px (lx), vt.py (kSpecBottom), std::max (0.5f, (major ? 1.0f : 0.7f) * s));
            if (major)
            {
                const juce::String lbl = f >= 1000 ? (juce::String (f / 1000) + "k") : juce::String (f);
                g.setColour (axisCol);
                g.drawText (lbl, vt.rectF (lx - 18.0f, 269.0f, 36.0f, 16.0f), juce::Justification::centred, false);
            }
        }

        // Horizontal wet-gain dB grid (-24..+12 dB) & right-axis labels
        for (int dbVal : { -24, -18, -12, -6, 0, 6, 12 })
        {
            const float ly = gainDbToLogicalY (static_cast<double> (dbVal));
            g.setColour (dbVal == 0 ? axisCol.withAlpha (0.52f) : scopeGridMinorColour());
            g.drawLine (vt.px (kSpecLeft), vt.py (ly), vt.px (kSpecRight), vt.py (ly),
                        std::max (0.6f, (dbVal == 0 ? 1.15f : 0.7f) * s));
            if (dbVal % 12 == 0)
            {
                const float textY = std::clamp (ly - 6.0f, 120.0f, 256.0f);
                const juce::String lbl = (dbVal > 0 ? "+" : "") + juce::String (dbVal);
                g.setColour (axisCol);
                g.setFont (font (std::clamp (10.4f * s, 7.5f, 19.0f), Weight::semibold));
                g.drawText (lbl, vt.rectF (899.0f, textY, 28.0f, 14.0f), juce::Justification::centredRight, false);
            }
        }

        // Clipped plot curves: live spectra + 3 band crossover envelopes + gold summed gain curve
        {
            juce::Graphics::ScopedSaveState clipGuard (g);
            g.reduceClipRegion (clipRect.toNearestInt());

            // 1. Live FFT Input (dotted) & Output (translucent mint fill + stroke) when non-silent
            if (currentSpectrum.valid)
            {
                auto hasEnergy = [] (const std::array<float, spectrumPoints>& arr) noexcept
                {
                    for (float v : arr)
                        if (v > -115.0f)
                            return true;
                    return false;
                };

                auto buildFftPath = [&] (const std::array<float, spectrumPoints>& arr, bool closeFill) -> juce::Path
                {
                    juce::Path path;
                    float prevY = kSpecBottom;
                    for (int j = 0; j < spectrumPoints; ++j)
                    {
                        const float lx = kSpecLeft + static_cast<float> (j);
                        const double f = logicalXToFreq (lx);
                        const double m = static_cast<double> (arr[static_cast<size_t> (j)]);
                        const float rawY = static_cast<float> (std::clamp (267.0 - (m + 95.0 + 2.25 * std::log2 (f / 1000.0)) * 1.82,
                                                                           static_cast<double> (kSpecTop),
                                                                           static_cast<double> (kSpecBottom + 2.0f)));
                        prevY = (j == 0) ? rawY : (prevY * 0.46f + rawY * 0.54f);
                        const float px = vt.px (lx);
                        const float py = vt.py (prevY);
                        if (j == 0)
                            path.startNewSubPath (px, py);
                        else
                            path.lineTo (px, py);
                    }
                    if (closeFill)
                    {
                        path.lineTo (vt.px (kSpecRight), vt.py (kSpecBottom + 1.0f));
                        path.lineTo (vt.px (kSpecLeft), vt.py (kSpecBottom + 1.0f));
                        path.closeSubPath();
                    }
                    return path;
                };

                if (hasEnergy (currentSpectrum.postDb))
                {
                    const auto postFill = buildFftPath (currentSpectrum.postDb, true);
                    const auto postLine = buildFftPath (currentSpectrum.postDb, false);
                    const auto mintCol = outputTraceColour();
                    juce::ColourGradient mist (mintCol.withAlpha (0.42f), clipRect.getX(), clipRect.getY(),
                                               mintCol.withAlpha (0.04f), clipRect.getX(), clipRect.getBottom(), false);
                    mist.addColour (0.5, mintCol.withAlpha (0.14f));
                    g.setGradientFill (mist);
                    g.fillPath (postFill);
                    g.setColour (mintCol.withAlpha (0.83f));
                    g.strokePath (postLine, juce::PathStrokeType (std::max (0.9f, 1.15f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }

                if (hasEnergy (currentSpectrum.preDb))
                {
                    const auto preLine = buildFftPath (currentSpectrum.preDb, false);
                    juce::Path dashedPre;
                    const float dashes[2] = { std::max (1.5f, 2.0f * s), std::max (2.0f, 3.0f * s) };
                    juce::PathStrokeType (std::max (0.9f, 1.15f * s)).createDashedStroke (dashedPre, preLine, dashes, 2);
                    g.setColour (inputTraceColour().withAlpha (0.56f));
                    g.fillPath (dashedPre);
                }
            }

            // 2. Three colored Linkwitz-Riley 24 dB/oct crossover envelopes + summed gold guide
            const double sr = currentSpectrum.valid ? currentSpectrum.sampleRate : 48000.0;
            std::array<double, spectrumPoints> sumLin {};
            constexpr int sampleStep = 2;

            for (int k = 0; k < numBands; ++k)
            {
                const double bandLin = bandGainLinear (cachedParams[static_cast<size_t> (sd::pLowGain + 4 * k)]);
                juce::Path strokeP;
                juce::Path fillP;
                bool started = false;
                for (int j = 0; j < spectrumPoints; j += sampleStep)
                {
                    const float lx = kSpecLeft + static_cast<float> (j);
                    const double f = logicalXToFreq (lx);
                    const auto w = sd::crossoverWeights (f, cachedParams[sd::pLowMidHz], cachedParams[sd::pMidHighHz], sr);
                    const double gLin = w[static_cast<size_t> (k)] * bandLin;
                    sumLin[static_cast<size_t> (j)] += gLin;
                    const double gDb = 20.0 * std::log10 (std::max (gLin, 1.0e-6));
                    const float ly = static_cast<float> (static_cast<double> (kSpecTop) + (12.0 - gDb) * static_cast<double> (kSpecHeight) / 36.0);
                    const float clampedLy = std::clamp (ly, kSpecTop - 60.0f, kSpecBottom + 60.0f);
                    const float px = vt.px (lx);
                    const float py = vt.py (clampedLy);
                    if (! started)
                    {
                        strokeP.startNewSubPath (px, py);
                        fillP.startNewSubPath (px, py);
                        started = true;
                    }
                    else
                    {
                        strokeP.lineTo (px, py);
                        fillP.lineTo (px, py);
                    }
                }
                // Ensure final right-edge point
                {
                    const int j = spectrumPoints - 1;
                    const double f = logicalXToFreq (kSpecRight);
                    const auto w = sd::crossoverWeights (f, cachedParams[sd::pLowMidHz], cachedParams[sd::pMidHighHz], sr);
                    const double gLin = w[static_cast<size_t> (k)] * bandLin;
                    sumLin[static_cast<size_t> (j)] = (k == 0 ? 0.0 : sumLin[static_cast<size_t> (j)]) + gLin;
                    const double gDb = 20.0 * std::log10 (std::max (gLin, 1.0e-6));
                    const float ly = std::clamp (static_cast<float> (static_cast<double> (kSpecTop) + (12.0 - gDb) * static_cast<double> (kSpecHeight) / 36.0),
                                                 kSpecTop - 60.0f, kSpecBottom + 60.0f);
                    strokeP.lineTo (vt.px (kSpecRight), vt.py (ly));
                    fillP.lineTo (vt.px (kSpecRight), vt.py (ly));
                }
                fillP.lineTo (vt.px (kSpecRight), vt.py (kSpecBottom + 2.0f));
                fillP.lineTo (vt.px (kSpecLeft), vt.py (kSpecBottom + 2.0f));
                fillP.closeSubPath();

                const juce::Colour col = bandScopeColour (k);
                g.setColour (col.withAlpha (bypassed ? 0.035f : 0.105f));
                g.fillPath (fillP);
                g.setColour (col.withAlpha (bypassed ? 0.30f : 0.70f));
                g.strokePath (strokeP, juce::PathStrokeType (std::max (1.0f, 1.3f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 3. Summed gold wet gain envelope curve
            juce::Path goldPath;
            bool goldStarted = false;
            for (int j = 0; j < spectrumPoints; j += sampleStep)
            {
                const float lx = kSpecLeft + static_cast<float> (j);
                const double gDb = 20.0 * std::log10 (std::max (sumLin[static_cast<size_t> (j)], 1.0e-6));
                const float ly = std::clamp (static_cast<float> (static_cast<double> (kSpecTop) + (12.0 - gDb) * static_cast<double> (kSpecHeight) / 36.0),
                                             kSpecTop - 60.0f, kSpecBottom + 60.0f);
                if (! goldStarted)
                {
                    goldPath.startNewSubPath (vt.px (lx), vt.py (ly));
                    goldStarted = true;
                }
                else
                {
                    goldPath.lineTo (vt.px (lx), vt.py (ly));
                }
            }
            {
                const double gDb = 20.0 * std::log10 (std::max (sumLin[spectrumPoints - 1], 1.0e-6));
                const float ly = std::clamp (static_cast<float> (static_cast<double> (kSpecTop) + (12.0 - gDb) * static_cast<double> (kSpecHeight) / 36.0),
                                             kSpecTop - 60.0f, kSpecBottom + 60.0f);
                goldPath.lineTo (vt.px (kSpecRight), vt.py (ly));
            }

            const juce::Colour gold = goldScopeColour();
            g.setColour (gold.withAlpha (0.10f));
            g.strokePath (goldPath, juce::PathStrokeType (std::max (3.0f, 5.0f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (bypassed ? axisCol : gold);
            g.strokePath (goldPath, juce::PathStrokeType (std::max (1.5f, 2.15f * s), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    void MrSpectralDelayView::paintBandCards (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        const bool syncOn = isTempoSyncEnabled();
        const bool showRange = (s >= 0.70f);
        const juce::String lowMidStr = formatFrequency (cachedParams[sd::pLowMidHz]);
        const juce::String midHighStr = formatFrequency (cachedParams[sd::pMidHighHz]);

        for (int k = 0; k < numBands; ++k)
        {
            const float l = 12.0f + 315.0f * static_cast<float> (k);
            const juce::Colour bandCol = bypassed ? colour::textDim : bandPanelColour (k);
            const auto card = vt.rectF (l, 310.0f, 306.0f, 150.0f);

            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, 10.0f * s);
            g.setColour (cardHairlineColour());
            g.drawRoundedRectangle (card, 10.0f * s, 1.0f);

            // Numbered badge (1, 2, 3)
            const auto badge = vt.rectF (l + 13.0f, 322.0f, 20.0f, 20.0f);
            g.setColour (bandCol);
            g.fillRoundedRectangle (badge, 6.0f * s);
            g.setColour (textOnColour (bandCol));
            g.setFont (font (std::clamp (11.6f * s, 8.0f, 22.0f), Weight::semibold));
            g.drawText (juce::String (k + 1), badge, juce::Justification::centred, false);

            // Band title
            g.setColour (colour::text);
            g.setFont (font (std::clamp (14.0f * s, 9.5f, 26.0f), Weight::semibold));
            g.drawText (juce::String (kBandNames[static_cast<size_t> (k)]) + " Band",
                        vt.rectF (l + 41.0f, 321.0f, 120.0f, 22.0f), juce::Justification::centredLeft, false);

            // Secondary band range label (omitted at compact sizes before shrinking knobs)
            if (showRange)
            {
                juce::String rangeStr;
                if (k == 0)
                    rangeStr = "20 Hz " + utf8EnDash() + " " + lowMidStr;
                else if (k == 1)
                    rangeStr = lowMidStr + " " + utf8EnDash() + " " + midHighStr;
                else
                    rangeStr = midHighStr + " " + utf8EnDash() + " 20 kHz";
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (11.6f * s, 8.0f, 22.0f), Weight::medium));
                g.drawText (rangeStr, vt.rectF (l + 150.0f, 322.0f, 142.0f, 20.0f), juce::Justification::centredRight, true);
            }

            // Header divider hairline + 65 px colored accent segment
            g.setColour (cardHairlineColour());
            g.drawLine (vt.px (l + 14.0f), vt.py (349.0f), vt.px (l + 292.0f), vt.py (349.0f), 1.0f);
            g.setColour (bandCol);
            g.drawLine (vt.px (l + 14.0f), vt.py (349.0f), vt.px (l + 79.0f), vt.py (349.0f), std::max (1.5f, 2.0f * s));

            // Knob labels below the 3 dials
            const float lblSz = std::clamp (12.1f * s, 8.5f, 24.0f);
            g.setFont (font (lblSz, Weight::medium));
            g.setColour (colour::text);
            g.drawText (syncOn ? "Division" : "Time", vt.rectF (l + 48.0f - 44.0f, 415.0f, 88.0f, 16.0f), juce::Justification::centred, false);
            g.drawText ("Feedback", vt.rectF (l + 145.0f - 44.0f, 415.0f, 88.0f, 16.0f), juce::Justification::centred, false);

            g.setFont (font (lblSz, Weight::semibold));
            g.setColour (bandCol);
            g.drawText ("Gain", vt.rectF (l + 251.0f - 44.0f, 415.0f, 88.0f, 16.0f), juce::Justification::centred, false);
        }
    }

    void MrSpectralDelayView::paintBottomPanel (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        const auto card = vt.rectF (12.0f, 471.0f, 936.0f, 158.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (card, 10.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (card, 10.0f * s, 1.0f);

        // Center column vertical separators (x = 344 and x = 616 -> 272 px center column for Overall Gain)
        g.drawLine (vt.px (344.0f), vt.py (489.0f), vt.px (344.0f), vt.py (611.0f), 1.0f);
        g.drawLine (vt.px (616.0f), vt.py (489.0f), vt.px (616.0f), vt.py (611.0f), 1.0f);

        // Section tags
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (10.7f * s, 7.5f, 20.0f), Weight::semibold));
        g.drawText ("CROSSOVERS", vt.rectF (28.0f, 483.0f, 130.0f, 18.0f), juce::Justification::centredLeft, false);
        g.drawText ("GLOBAL", vt.rectF (633.0f, 483.0f, 100.0f, 18.0f), juce::Justification::centredLeft, false);

        // Labels above side knobs (y = 511)
        const float lblSz = std::clamp (12.6f * s, 8.5f, 24.0f);
        g.setColour (colour::text);
        g.setFont (font (lblSz, Weight::medium));
        g.drawText ("Low / Mid", vt.rectF (100.0f - 52.0f, 498.0f, 104.0f, 18.0f), juce::Justification::centred, false);
        g.drawText ("Mid / High", vt.rectF (258.0f - 52.0f, 498.0f, 104.0f, 18.0f), juce::Justification::centred, false);
        g.drawText ("Glide", vt.rectF (702.0f - 46.0f, 498.0f, 92.0f, 18.0f), juce::Justification::centred, false);
        g.drawText ("Mix", vt.rectF (860.0f - 46.0f, 498.0f, 92.0f, 18.0f), juce::Justification::centred, false);

        // Overall Gain scale limit labels (-18 and +18) around (480, 539)
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.0f * s, 8.0f, 20.0f), Weight::medium));
        g.drawText (utf8Minus() + "18", vt.rectF (480.0f - 71.0f - 18.0f, 571.0f, 36.0f, 16.0f), juce::Justification::centred, false);
        g.drawText ("+18", vt.rectF (480.0f + 71.0f - 18.0f, 571.0f, 36.0f, 16.0f), juce::Justification::centred, false);
    }

    void MrSpectralDelayView::paintFooter (juce::Graphics& g, const ViewTransform& vt) const
    {
        const float s = vt.s;
        g.setColour (cardHairlineColour());
        g.drawLine (vt.px (12.0f), vt.py (639.0f), vt.px (948.0f), vt.py (639.0f), 1.0f);
        g.drawLine (vt.px (309.0f), vt.py (651.0f), vt.px (309.0f), vt.py (671.0f), 1.0f);

        // Output Peak pill (x = 656, y = 647, w = 144, h = 28)
        const auto peakPill = vt.rectF (656.0f, 647.0f, 144.0f, 28.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (peakPill, 5.0f * s);
        g.setColour (cardHairlineColour());
        g.drawRoundedRectangle (peakPill, 5.0f * s, 1.0f);

        const juce::String peakStr = bypassed ? "Bypassed" : ("Peak  " + formatPeakDb (livePeakDb));
        const juce::Colour peakCol = bypassed ? colour::textDim
                                   : (livePeakDb > 0.0f ? colour::danger : ensureContrastAgainst (colour::success, colour::canvas, 4.5));
        g.setColour (peakCol);
        g.setFont (font (std::clamp (12.0f * s, 8.5f, 24.0f), Weight::semibold));
        g.drawText (peakStr, peakPill.reduced (4.0f, 0.0f), juce::Justification::centred, true);
    }

    void MrSpectralDelayView::paintHoverProbe (juce::Graphics& g, const ViewTransform& vt) const
    {
        if (hoverText.isEmpty())
            return;
        const float s = vt.s;
        const float fSz = std::clamp (11.5f * s, 8.5f, 22.0f);
        const auto f = font (fSz, Weight::medium);
        const float textW = std::max (80.0f, juce::GlyphArrangement::getStringWidth (f, hoverText) + 18.0f * s);
        const float boxH = std::max (20.0f, 24.0f * s);

        const float cx = vt.px (std::clamp (hoverLogicalPt.x, 110.0f, 830.0f));
        const float yLogical = hoverLogicalPt.y > 207.0f ? (hoverLogicalPt.y - 34.0f) : (hoverLogicalPt.y + 14.0f);
        const auto box = juce::Rectangle<float> (cx - textW * 0.5f, vt.py (yLogical), textW, boxH);

        g.setColour (colour::raised.withAlpha (0.95f));
        g.fillRoundedRectangle (box, 6.0f * s);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (box, 6.0f * s, 1.0f);
        g.setColour (colour::text);
        g.setFont (f);
        g.drawText (hoverText, box, juce::Justification::centred, false);
    }
}
