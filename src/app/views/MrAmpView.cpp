#include "MrAmpView.h"

#include "../GuideLibrary.h"
#include "../SetupSettings.h"

#include <ms/dsp/PhaseAlign.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <numbers>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr double kTwoPi = 2.0 * std::numbers::pi;
        constexpr float kKnobStartRad = 221.0f * (std::numbers::pi_v<float> / 180.0f); // -139 deg from 12 o'clock
        constexpr float kKnobEndRad   = 499.0f * (std::numbers::pi_v<float> / 180.0f); // +139 deg from 12 o'clock
        constexpr float kSpecFloorDb  = -90.0f;

        // Logical graph interior on 960x508 artboard (matches Mr-Amp-v5.1-Antigravity.md)
        constexpr float kGraphLeft   = 60.0f;
        constexpr float kGraphTop    = 136.0f;
        constexpr float kGraphWidth  = 496.0f;
        constexpr float kGraphHeight = 162.0f;
        constexpr float kGraphBottom = kGraphTop + kGraphHeight; // 298.0f
        constexpr float kGraphZeroY  = 217.0f;

        constexpr std::array<double, 3> kToneNodeFreqs {{ 115.0, 580.0, 2600.0 }};
        constexpr std::array<int, 3> kToneNodeParamIndices {{
            dsp::mrAmp::bassIndex, dsp::mrAmp::midIndex, dsp::mrAmp::trebleIndex
        }};
        constexpr std::array<const char*, 3> kToneNodeNames {{ "Bass", "Mid", "Treble" }};
        constexpr std::array<float, 3> kToneNodeDbPerUnit {{ 1.8f, 1.8f, 2.0f }};

        constexpr std::array<const char*, MrAmpView::numParams> kParamIds {{
            "mode", "inputDb", "drive", "bass", "mid", "treble", "presence",
            "cabModel", "cabBypass", "oversample", "outputDb",
            "cabMode", "irBlend", "irAlign", "irTrimDb"
        }};

        constexpr std::array<float, MrAmpView::numParams> kParamMin {{
            0.0f, -18.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 0.0f, -24.0f,
            0.0f, 0.0f, 0.0f, -18.0f
        }};

        constexpr std::array<float, MrAmpView::numParams> kParamMax {{
            2.0f, 18.0f, 1.0f, 10.0f, 10.0f, 10.0f, 10.0f,
            3.0f, 1.0f, 1.0f, 12.0f,
            1.0f, 1.0f, 1.0f, 18.0f
        }};

        constexpr std::array<float, MrAmpView::numParams> kParamDefault {{
            1.0f, 0.0f, 0.45f, 5.0f, 5.0f, 5.0f, 5.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.5f, 1.0f, 0.0f
        }};

        constexpr std::array<int, MrAmpView::numKnobs> kKnobParamIndices {{
            dsp::mrAmp::inputIndex,
            dsp::mrAmp::driveIndex,
            dsp::mrAmp::bassIndex,
            dsp::mrAmp::midIndex,
            dsp::mrAmp::trebleIndex,
            dsp::mrAmp::presenceIndex,
            dsp::mrAmp::outputIndex
        }};

        constexpr std::array<const char*, MrAmpView::numKnobs> kKnobLabels {{
            "Input", "Drive", "Bass", "Mid", "Treble", "Presence", "Output"
        }};

        constexpr std::array<float, MrAmpView::numKnobs> kKnobCentersX {{
            78.0f, 212.0f, 346.0f, 480.0f, 614.0f, 748.0f, 882.0f
        }};

        constexpr float kKnobCenterY = 401.0f;
        constexpr float kKnobBoxSide = 74.0f;

        constexpr std::array<const char*, 3> kVoicingLabels {{ "Clean", "Edge", "Driven" }};
        constexpr std::array<const char*, 2> kCabModeLabels {{ "Built-in", "User IR" }};
        constexpr std::array<const char*, 4> kCabModelLabels {{
            "1x12 Open", "2x12 Tweed", "4x12 Vintage", "4x12 Tight"
        }};

        struct BiquadCoeffs
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0;
            double a1 = 0.0, a2 = 0.0;

            [[nodiscard]] double magnitudeSq (double freqHz, double sampleRate) const noexcept
            {
                const double w = kTwoPi * freqHz / std::max (8000.0, sampleRate);
                const std::complex<double> z1 (std::cos (-w), std::sin (-w));
                const std::complex<double> z2 (std::cos (-2.0 * w), std::sin (-2.0 * w));
                const auto num = b0 + b1 * z1 + b2 * z2;
                const auto den = 1.0 + a1 * z1 + a2 * z2;
                const double denomSq = std::norm (den);
                return denomSq > 1.0e-18 ? (std::norm (num) / denomSq) : 1.0;
            }
        };

        [[nodiscard]] BiquadCoeffs makeHighPass (double sr, double freq, double q) noexcept
        {
            const double w = kTwoPi * freq / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) / (2.0 * q);
            const double a0 = 1.0 + alpha;
            return { (1.0 + c) * 0.5 / a0, -(1.0 + c) / a0, (1.0 + c) * 0.5 / a0,
                     (-2.0 * c) / a0, (1.0 - alpha) / a0 };
        }

        [[nodiscard]] BiquadCoeffs makeLowPass (double sr, double freq, double q) noexcept
        {
            const double w = kTwoPi * freq / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) / (2.0 * q);
            const double a0 = 1.0 + alpha;
            return { (1.0 - c) * 0.5 / a0, (1.0 - c) / a0, (1.0 - c) * 0.5 / a0,
                     (-2.0 * c) / a0, (1.0 - alpha) / a0 };
        }

        [[nodiscard]] BiquadCoeffs makePeak (double sr, double freq, double q, double db) noexcept
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w = kTwoPi * freq / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) / (2.0 * q);
            const double a0 = 1.0 + alpha / A;
            return { (1.0 + alpha * A) / a0, (-2.0 * c) / a0, (1.0 - alpha * A) / a0,
                     (-2.0 * c) / a0, (1.0 - alpha / A) / a0 };
        }

        [[nodiscard]] BiquadCoeffs makeLowShelf (double sr, double freq, double db) noexcept
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w = kTwoPi * freq / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) * 0.5 * std::sqrt (2.0);
            const double sa = 2.0 * std::sqrt (A) * alpha;
            const double a0 = (A + 1.0) + (A - 1.0) * c + sa;
            return { (A * ((A + 1.0) - (A - 1.0) * c + sa)) / a0,
                     (2.0 * A * ((A - 1.0) - (A + 1.0) * c)) / a0,
                     (A * ((A + 1.0) - (A - 1.0) * c - sa)) / a0,
                     (-2.0 * ((A - 1.0) + (A + 1.0) * c)) / a0,
                     ((A + 1.0) + (A - 1.0) * c - sa) / a0 };
        }

        [[nodiscard]] BiquadCoeffs makeHighShelf (double sr, double freq, double db) noexcept
        {
            const double A = std::pow (10.0, db / 40.0);
            const double w = kTwoPi * freq / sr;
            const double c = std::cos (w);
            const double alpha = std::sin (w) * 0.5 * std::sqrt (2.0);
            const double sa = 2.0 * std::sqrt (A) * alpha;
            const double a0 = (A + 1.0) - (A - 1.0) * c + sa;
            return { (A * ((A + 1.0) + (A - 1.0) * c + sa)) / a0,
                     (-2.0 * A * ((A - 1.0) + (A + 1.0) * c)) / a0,
                     (A * ((A + 1.0) + (A - 1.0) * c - sa)) / a0,
                     (2.0 * ((A - 1.0) - (A + 1.0) * c)) / a0,
                     ((A + 1.0) - (A - 1.0) * c - sa) / a0 };
        }

        [[nodiscard]] juce::Point<float> polarPoint (juce::Point<float> centre, float radius, float angleRadFromTop) noexcept
        {
            return { centre.x + radius * std::sin (angleRadFromTop),
                     centre.y - radius * std::cos (angleRadFromTop) };
        }

        [[nodiscard]] juce::String formatDbSigned (double v)
        {
            const double rounded = std::abs (v) < 0.05 ? 0.0 : v;
            return (rounded > 0.05 ? "+" : "") + juce::String (rounded, 1) + " dB";
        }

        [[nodiscard]] std::optional<float> parseParamText (int paramIndex, const juce::String& raw)
        {
            auto s = raw.trim().toLowerCase();
            if (s.isEmpty())
                return std::nullopt;

            if (paramIndex == dsp::mrAmp::modeIndex)
            {
                if (s == "clean") return 0.0f;
                if (s == "edge") return 1.0f;
                if (s == "driven") return 2.0f;
            }
            if (paramIndex == dsp::mrAmp::cabModeIndex)
            {
                if (s == "built-in" || s == "builtin") return 0.0f;
                if (s == "user ir" || s == "ir") return 1.0f;
            }
            if (paramIndex == dsp::mrAmp::cabBypassIndex
                || paramIndex == dsp::mrAmp::oversampleIndex
                || paramIndex == dsp::mrAmp::irAlignIndex)
            {
                if (s == "on" || s == "true" || s == "yes" || s == "1") return 1.0f;
                if (s == "off" || s == "false" || s == "no" || s == "0") return 0.0f;
            }

            s = s.replace ("db", {})
                 .replace ("%", {})
                 .replace (",", ".")
                 .trim();
            if (s.isEmpty())
                return std::nullopt;

            char* endPtr = nullptr;
            const double parsed = std::strtod (s.toRawUTF8(), &endPtr);
            if (endPtr == s.toRawUTF8() || ! std::isfinite (parsed))
                return std::nullopt;

            double value = parsed;
            if (paramIndex == dsp::mrAmp::driveIndex || paramIndex == dsp::mrAmp::irBlendIndex)
            {
                if (raw.containsChar ('%') || value > 1.0001)
                    value *= 0.01;
            }

            const size_t idx = static_cast<size_t> (std::clamp (paramIndex, 0, MrAmpView::numParams - 1));
            return static_cast<float> (std::clamp (value,
                                                   static_cast<double> (kParamMin[idx]),
                                                   static_cast<double> (kParamMax[idx])));
        }

        // Exact windowed-sinc resampler matching src/dsp/src/MrAmp.cpp for User IR preview curve
        std::vector<float> resampleIrForDisplay (const std::vector<float>& src, double srcSr, double dstSr)
        {
            if (src.empty())
                return {};
            if (srcSr <= 0.0) srcSr = dstSr;
            if (dstSr <= 0.0) dstSr = 48000.0;

            if (std::abs (srcSr - dstSr) < 1.0e-3)
            {
                const size_t n = std::min (src.size(), static_cast<size_t> (dsp::mrAmp::maxIrSamples));
                std::vector<float> out (n);
                for (size_t i = 0; i < n; ++i)
                    out[i] = std::isfinite (src[i]) ? std::clamp (src[i], -32.0f, 32.0f) : 0.0f;
                return out;
            }

            const double ratio = dstSr / srcSr;
            const size_t outLen = std::min<size_t> (
                static_cast<size_t> (dsp::mrAmp::maxIrSamples),
                std::max<size_t> (1u, static_cast<size_t> (std::ceil (static_cast<double> (src.size()) * ratio))));

            constexpr int halfWidth = 8;
            const double cutoff = std::min (1.0, ratio);
            const double gainScale = (srcSr / dstSr) * cutoff;

            std::vector<float> out (outLen, 0.0f);
            for (size_t i = 0; i < outLen; ++i)
            {
                const double srcPos = static_cast<double> (i) / ratio;
                const int centre = static_cast<int> (std::floor (srcPos));
                double sum = 0.0;
                for (int k = centre - halfWidth + 1; k <= centre + halfWidth; ++k)
                {
                    if (k < 0 || k >= static_cast<int> (src.size()))
                        continue;
                    const double d = srcPos - static_cast<double> (k);
                    const double x = d * cutoff;
                    const double sinc = std::abs (x) < 1.0e-9 ? 1.0 : std::sin (std::numbers::pi * x) / (std::numbers::pi * x);
                    const double u = (d + static_cast<double> (halfWidth)) / static_cast<double> (2 * halfWidth);
                    const double win = (u >= 0.0 && u <= 1.0)
                        ? (0.42 - 0.5 * std::cos (kTwoPi * u) + 0.08 * std::cos (2.0 * kTwoPi * u))
                        : 0.0;
                    const float samp = src[static_cast<size_t> (k)];
                    if (std::isfinite (samp))
                        sum += static_cast<double> (samp) * sinc * win;
                }
                out[i] = static_cast<float> (std::clamp (sum * gainScale, -32.0, 32.0));
            }
            return out;
        }

        std::vector<float> shiftIrChannel (const std::vector<float>& src, int lag)
        {
            if (src.empty() || lag == 0)
                return src;
            const int n = static_cast<int> (src.size());
            const int outN = std::min (dsp::mrAmp::maxIrSamples, std::max (n, n - lag));
            std::vector<float> out (static_cast<size_t> (std::max (1, outN)), 0.0f);
            for (int i = 0; i < static_cast<int> (out.size()); ++i)
            {
                const int srcIdx = i + lag;
                if (srcIdx >= 0 && srcIdx < n)
                    out[static_cast<size_t> (i)] = src[static_cast<size_t> (srcIdx)];
            }
            return out;
        }

        bool loadWavIrChannels (const std::string& path, dsp::mrAmp::RawIr& rawOut)
        {
            rawOut = {};
            if (path.empty())
                return false;
            const juce::File file (juce::String::fromUTF8 (path.c_str()));
            if (! file.existsAsFile())
                return false;

            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (file.createInputStream().release(), true));
            if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
                return false;

            const int numSamples = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples, 65536));
            const int numCh = static_cast<int> (std::min<unsigned int> (reader->numChannels, 2u));
            juce::AudioBuffer<float> buf (numCh, numSamples);
            if (! reader->read (&buf, 0, numSamples, 0, true, numCh > 1))
                return false;

            rawOut.sampleRate = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;
            rawOut.left.assign (buf.getReadPointer (0), buf.getReadPointer (0) + numSamples);
            if (numCh > 1)
                rawOut.right.assign (buf.getReadPointer (1), buf.getReadPointer (1) + numSamples);
            else
                rawOut.right = rawOut.left;
            return true;
        }

        void computeIrComplexCurve (const std::vector<float>& taps,
                                    double sampleRate,
                                    std::array<std::complex<double>, MrAmpView::responsePoints>& out) noexcept
        {
            const double sr = std::max (8000.0, sampleRate);
            const size_t len = taps.size();
            for (int n = 0; n < MrAmpView::responsePoints; ++n)
            {
                const double t = static_cast<double> (n) / static_cast<double> (MrAmpView::responsePoints - 1);
                const double hz = 20.0 * std::pow (1000.0, t);
                const double w = kTwoPi * hz / sr;
                const double r = std::cos (w);
                const double sn = -std::sin (w);
                double cx = 1.0, cy = 0.0;
                double accRe = 0.0, accIm = 0.0;
                for (size_t k = 0; k < len; ++k)
                {
                    const double h = static_cast<double> (taps[k]);
                    accRe += cx * h;
                    accIm += cy * h;
                    const double nx = cx * r - cy * sn;
                    cy = cx * sn + cy * r;
                    cx = nx;
                    if ((k & 127u) == 127u)
                    {
                        const double inv = 1.0 / std::hypot (cx, cy);
                        cx *= inv;
                        cy *= inv;
                    }
                }
                out[static_cast<size_t> (n)] = { accRe, accIm };
            }
        }

        // Scrollable Look-token-styled guide page used by the non-modal Help overlay
        struct HelpPage final : public juce::Component
        {
            explicit HelpPage (const model::guides::Guide& g) : guide (g) { setOpaque (true); }

            int layoutFor (int width)
            {
                layouts.clear();
                const float w = static_cast<float> (std::max (220, width)) - 2.0f * pad;
                float y = pad;
                auto addBlock = [&] (const juce::String& text, const juce::Font& f, const juce::Colour& c, float gapAfter)
                {
                    juce::AttributedString a;
                    a.setWordWrap (juce::AttributedString::byWord);
                    a.append (text, f, c);
                    juce::TextLayout tl;
                    tl.createLayout (a, w);
                    const float blockH = tl.getHeight();
                    layouts.push_back ({ std::move (tl), y });
                    y += blockH + gapAfter;
                };
                addBlock (juce::String::fromUTF8 (guide.title.c_str()), font (16.5f, Weight::semibold), colour::text, 6.0f);
                addBlock (juce::String::fromUTF8 (guide.summary.c_str()), font (12.0f), colour::textDim, 14.0f);
                int idx = 1;
                for (const auto& step : guide.steps)
                {
                    addBlock (juce::String (idx++) + ". " + juce::String::fromUTF8 (step.title.c_str()),
                              font (13.0f, Weight::semibold), colour::text, 3.0f);
                    addBlock (juce::String::fromUTF8 (step.body.c_str()),
                              font (12.0f), colour::textDim, step.hint.empty() ? 14.0f : 4.0f);
                    if (! step.hint.empty())
                        addBlock ("Tip: " + juce::String::fromUTF8 (step.hint.c_str()),
                                  font (11.2f, Weight::medium), colour::accent, 14.0f);
                }
                return juce::roundToInt (y + pad);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                for (const auto& b : layouts)
                    b.layout.draw (g, juce::Rectangle<float> (pad, b.y,
                                                              static_cast<float> (getWidth()) - 2.0f * pad,
                                                              b.layout.getHeight()));
            }

            struct Block { juce::TextLayout layout; float y; };
            static constexpr float pad = 16.0f;
            const model::guides::Guide& guide;
            std::vector<Block> layouts;
        };

        struct HelpContent final : public juce::Component
        {
            explicit HelpContent (const model::guides::Guide& g) : page (g)
            {
                viewport.setViewedComponent (&page, false);
                viewport.setScrollBarsShown (true, false);
                viewport.setWantsKeyboardFocus (true);
                addAndMakeVisible (viewport);
            }

            ~HelpContent() override { viewport.setViewedComponent (nullptr, false); }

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
                page.repaint();
                repaint();
            }

            HelpPage page;
            juce::Viewport viewport;
        };
    }

    // =========================================================================
    // Local v5.1 Knob LookAndFeel (scoped strictly to MrAmpView's 7 knobs)
    // =========================================================================
    struct MrAmpView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrAmpView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& slider) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const float scale = side / kKnobBoxSide;
            const int knobSlot = static_cast<int> (slider.getProperties().getWithDefault ("ampKnobSlot", 0));
            const bool isDrive = (knobSlot == 1);
            const float r = (isDrive ? 29.0f : 27.0f) * scale;
            const auto c = bounds.getCentre();
            const float angle = startAngle + pos * (endAngle - startAngle);

            const auto& lk = currentLook();
            const bool compact = owner.currentScale() < 0.70f;
            const juce::Colour activeCol = owner.semanticColourForKnob (knobSlot);
            const juce::Colour dialCol = colour::controlHover;
            const juce::Colour shadeCol = colour::canvas;
            const juce::Colour trackCol = colour::panel.interpolatedWith (colour::text, 0.27f);
            const juce::Colour hairline = owner.cardHairlineColour();
            const juce::Colour strokeCol = owner.controlStrokeColour();

            // 1. Soft drop shadow beneath knob
            {
                const float shR = r + 10.0f * scale;
                const auto shC = c.translated (0.0f, 5.0f * scale);
                juce::ColourGradient shGrad (shadeCol.withAlpha (lk.dark ? 0.85f : 0.30f), shC.x, shC.y,
                                             shadeCol.withAlpha (0.0f), shC.x + shR, shC.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (shC.x - shR, shC.y - shR, shR * 2.0f, shR * 2.0f);
            }

            // 2. Dark recessed well behind arc
            const float wellR = r + 2.0f * scale;
            g.setColour (shadeCol);
            g.fillEllipse (c.x - wellR, c.y - wellR, wellR * 2.0f, wellR * 2.0f);
            g.drawEllipse (c.x - wellR, c.y - wellR, wellR * 2.0f, wellR * 2.0f, std::max (0.6f, 1.2f * scale));

            // 3. 30 perimeter ticks (-139 .. +139 deg)
            constexpr int numTicks = 30;
            for (int j = 0; j <= numTicks; ++j)
            {
                const bool major = (j % 5 == 0);
                if (! major && compact && (j % 2 != 0))
                    continue;
                const float frac = static_cast<float> (j) / static_cast<float> (numTicks);
                const float a = startAngle + frac * (endAngle - startAngle);
                const auto p1 = polarPoint (c, r + 4.4f * scale, a);
                const auto p2 = polarPoint (c, r + (major ? 7.2f : 5.2f) * scale, a);
                g.setColour (major ? colour::textDim : strokeCol);
                g.drawLine (p1.x, p1.y, p2.x, p2.y, (major ? 1.65f : 1.1f) * std::max (0.55f, scale));
            }

            // 4. Value track & anchor (Drive from 0%; Input/Output from 0 dB; Tone/Presence from 5.0 center)
            float zeroAngle = startAngle;
            if (! isDrive)
            {
                const int paramIdx = kKnobParamIndices[static_cast<size_t> (std::clamp (knobSlot, 0, MrAmpView::numKnobs - 1))];
                const double zeroVal = (paramIdx == dsp::mrAmp::inputIndex || paramIdx == dsp::mrAmp::outputIndex) ? 0.0 : 5.0;
                zeroAngle = startAngle + static_cast<float> (slider.valueToProportionOfLength (zeroVal)) * (endAngle - startAngle);
            }

            if (std::abs (angle - zeroAngle) > 0.004f)
            {
                const float a0 = std::min (zeroAngle, angle);
                const float a1 = std::max (zeroAngle, angle);
                juce::Path gp;
                gp.addCentredArc (c.x, c.y, r, r, 0.0f, a0, a1, true);
                g.setColour (activeCol.withAlpha (lk.dark ? 0.16f : 0.10f));
                g.strokePath (gp, juce::PathStrokeType (std::max (2.0f, 8.5f * scale),
                                                        juce::PathStrokeType::curved,
                                                        juce::PathStrokeType::rounded));
            }

            {
                juce::Path bgArc;
                bgArc.addCentredArc (c.x, c.y, r, r, 0.0f, startAngle, endAngle, true);
                g.setColour (trackCol);
                g.strokePath (bgArc, juce::PathStrokeType (std::max (1.6f, (isDrive ? 4.3f : 3.2f) * scale),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            }

            if (std::abs (angle - zeroAngle) > 0.004f)
            {
                juce::Path valArc;
                valArc.addCentredArc (c.x, c.y, r, r, 0.0f,
                                      std::min (zeroAngle, angle), std::max (zeroAngle, angle), true);
                g.setColour (activeCol);
                g.strokePath (valArc, juce::PathStrokeType (std::max (1.8f, (isDrive ? 4.6f : 3.6f) * scale),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded));
            }

            // 5. Machined metallic outer ring, recessed batten, concentric grooves, domed cap
            const float outerR = std::max (4.0f, r - 3.0f * scale);
            {
                juce::ColourGradient outerGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.52f : 0.22f),
                                                c.x, c.y - outerR,
                                                dialCol.interpolatedWith (shadeCol, 0.65f),
                                                c.x, c.y + outerR, false);
                g.setGradientFill (outerGrad);
                g.fillEllipse (c.x - outerR, c.y - outerR, outerR * 2.0f, outerR * 2.0f);
                g.setColour (shadeCol);
                g.drawEllipse (c.x - outerR, c.y - outerR, outerR * 2.0f, outerR * 2.0f, std::max (0.6f, 1.1f * scale));
            }

            const float battenR = std::max (3.5f, r - 4.8f * scale);
            {
                juce::ColourGradient battenGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.16f : 0.08f),
                                                 c.x - battenR * 0.1f, c.y - battenR * 0.4f,
                                                 shadeCol,
                                                 c.x + battenR, c.y + battenR, true);
                g.setGradientFill (battenGrad);
                g.fillEllipse (c.x - battenR, c.y - battenR, battenR * 2.0f, battenR * 2.0f);
                g.setColour (shadeCol);
                g.drawEllipse (c.x - battenR, c.y - battenR, battenR * 2.0f, battenR * 2.0f, std::max (0.5f, 1.1f * scale));
            }

            if (! compact)
            {
                g.setColour (shadeCol.interpolatedWith (colour::text, 0.14f));
                const int ringCount = isDrive ? 5 : 4;
                for (int j = 0; j < ringCount; ++j)
                {
                    const float gr = r - (5.8f + static_cast<float> (j) * 1.2f) * scale;
                    if (gr > 3.0f)
                        g.drawEllipse (c.x - gr, c.y - gr, gr * 2.0f, gr * 2.0f, std::max (0.4f, 0.5f * scale));
                }
            }

            const float faceR = std::max (3.0f, r - (isDrive ? 10.5f : 9.6f) * scale);
            {
                juce::ColourGradient faceGrad (dialCol.interpolatedWith (colour::text, lk.dark ? 0.16f : 0.10f),
                                               c.x - faceR * 0.12f, c.y - faceR * 0.45f,
                                               dialCol.interpolatedWith (shadeCol, 0.45f),
                                               c.x + faceR, c.y + faceR, true);
                g.setGradientFill (faceGrad);
                g.fillEllipse (c.x - faceR, c.y - faceR, faceR * 2.0f, faceR * 2.0f);
                g.setColour (hairline);
                g.drawEllipse (c.x - faceR, c.y - faceR, faceR * 2.0f, faceR * 2.0f, std::max (0.5f, 0.9f * scale));
            }

            // 6. Pointer radial + accent pip on perimeter
            const auto pInner = polarPoint (c, faceR, angle);
            const auto pOuter = polarPoint (c, std::max (faceR + 1.5f, r - 3.6f * scale), angle);
            g.setColour (colour::text);
            g.drawLine (pInner.x, pInner.y, pOuter.x, pOuter.y, std::max (1.4f, (isDrive ? 3.2f : 2.6f) * scale));

            const auto pip = polarPoint (c, r, angle);
            const float pipR = std::max (1.6f, (isDrive ? 3.5f : 3.0f) * scale);
            g.setColour (activeCol);
            g.fillEllipse (pip.x - pipR, pip.y - pipR, pipR * 2.0f, pipR * 2.0f);
            g.setColour (shadeCol);
            g.drawEllipse (pip.x - pipR, pip.y - pipR, pipR * 2.0f, pipR * 2.0f, std::max (0.6f, 1.05f * scale));

            // 7. Keyboard focus ring
            if (slider.hasKeyboardFocus (false))
            {
                const float fR = r + 8.0f * scale;
                g.setColour (colour::accent);
                g.drawEllipse (c.x - fR, c.y - fR, fR * 2.0f, fR * 2.0f, 1.6f);
            }
        }

        MrAmpView& owner;
    };

    // =========================================================================
    // Token-styled choice pill button (In / Out / Hold / Clean / Edge / Driven / Built-in / User IR)
    // =========================================================================
    struct MrAmpView::ChoicePillButton final : public juce::Button
    {
        ChoicePillButton (MrAmpView& o, const juce::String& labelText)
            : juce::Button (labelText), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (labelText);
        }

        void setSelectedState (bool sel)
        {
            if (selected != sel)
            {
                selected = sel;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);
            const juce::Colour accentCol = owner.activeAccentColour();

            juce::Colour bg = selected ? accentCol
                                       : (down ? colour::controlDown
                                               : highlighted ? colour::controlHover : colour::raised);
            juce::Colour border = hasKeyboardFocus (false) ? colour::accent
                                                           : (selected ? accentCol : owner.controlStrokeColour());
            if (! isEnabled())
                bg = bg.withMultipliedAlpha (0.5f);

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const juce::Colour fg = selected ? (owner.bypassed ? colour::canvas : colour::onAccent)
                                             : (isEnabled() ? colour::text : colour::textDim);
            g.setColour (fg);
            g.setFont (font (std::clamp (13.0f * s, 9.0f, 15.5f), Weight::semibold));
            g.drawText (getButtonText(), r.reduced (3.0f, 0.0f), juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrAmpView& owner;
        bool selected = false;
    };

    // =========================================================================
    // Compact right-label pill toggle switch (4x OS / Cab / Align)
    // =========================================================================
    struct MrAmpView::CompactToggleSwitch final : public juce::Button
    {
        CompactToggleSwitch (MrAmpView& o, const juce::String& labelText)
            : juce::Button (labelText), owner (o)
        {
            setWantsKeyboardFocus (true);
            setClickingTogglesState (false);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (labelText);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const bool on = getToggleState();
            const float pillW = std::clamp (34.0f * s, 17.0f, 46.0f);
            const float pillH = std::clamp (18.0f * s, 10.0f, 24.0f);
            const auto track = juce::Rectangle<float> (r.getX() + 1.0f, r.getCentreY() - pillH * 0.5f, pillW, pillH);
            const float rad = pillH * 0.5f;

            const juce::Colour accentCol = owner.activeAccentColour();
            const juce::Colour trackBg = on ? accentCol
                                            : (down ? colour::controlDown
                                                    : highlighted ? colour::controlHover : colour::raised);
            g.setColour (trackBg);
            g.fillRoundedRectangle (track, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::lineStrong);
            g.drawRoundedRectangle (track, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const float thumbR = std::max (3.5f, pillH * 0.34f);
            const float thumbX = on ? (track.getRight() - rad) : (track.getX() + rad);
            g.setColour (on ? (owner.bypassed ? colour::canvas : colour::onAccent) : colour::textDim);
            g.fillEllipse (thumbX - thumbR, track.getCentreY() - thumbR, thumbR * 2.0f, thumbR * 2.0f);

            auto textRect = r.withLeft (track.getRight() + std::max (5.0f, 7.0f * s));
            g.setColour (isEnabled() ? colour::text : colour::textDim);
            g.setFont (font (std::clamp (12.4f * s, 8.8f, 14.5f), Weight::semibold));
            g.drawText (getButtonText(), textRect, juce::Justification::centredLeft, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                triggerClick();
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrAmpView& owner;
    };

    // =========================================================================
    // Built-in speaker cabinet selector card (with 1x12, 2x12, 4x12 vector artwork)
    // =========================================================================
    struct MrAmpView::CabModelCard final : public juce::Button
    {
        CabModelCard (MrAmpView& o, int modelIndex, const juce::String& name)
            : juce::Button (name), owner (o), cabIdx (modelIndex)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Cabinet " + name);
        }

        void setSelectedState (bool sel)
        {
            if (selected != sel)
            {
                selected = sel;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);
            const juce::Colour accentCol = owner.activeAccentColour();

            const juce::Colour bg = selected
                ? colour::panel.interpolatedWith (accentCol, 0.12f)
                : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::raised);
            const juce::Colour border = hasKeyboardFocus (false) ? colour::accent
                                                                 : (selected ? accentCol : owner.controlStrokeColour());
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, (selected || hasKeyboardFocus (false)) ? 1.45f : 1.0f);

            // Speaker cabinet enclosure icon (matches Mr-Amp-v5.1.svg 28x27 icon)
            const float iconW = std::clamp (28.0f * s, 16.0f, 40.0f);
            const float iconH = std::clamp (27.0f * s, 15.0f, 38.0f);
            const auto iconBox = juce::Rectangle<float> (r.getX() + 9.0f * s, r.getCentreY() - iconH * 0.5f, iconW, iconH);
            const juce::Colour spkCol = selected ? accentCol : colour::textDim;
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (iconBox, std::clamp (3.0f * s, 1.5f, 4.5f));
            g.setColour (spkCol);
            g.drawRoundedRectangle (iconBox, std::clamp (3.0f * s, 1.5f, 4.5f), std::max (0.8f, 1.0f * s));

            const int cones = (cabIdx == 0) ? 1 : (cabIdx == 1 ? 2 : 4);
            const float coneR = (cabIdx == 0 ? 8.6f : 4.6f) * (iconW / 28.0f);
            const float dx = 6.0f * (iconW / 28.0f);
            const float dy = 5.8f * (iconH / 27.0f);
            for (int k = 0; k < cones; ++k)
            {
                const float cx = iconBox.getCentreX() + (cabIdx > 0 ? ((k % 2) != 0 ? dx : -dx) : 0.0f);
                const float cy = iconBox.getCentreY() + (cabIdx > 1 ? (k > 1 ? dy : -dy) : 0.0f);
                g.setColour (colour::canvas.interpolatedWith (spkCol, 0.24f));
                g.fillEllipse (cx - coneR, cy - coneR, coneR * 2.0f, coneR * 2.0f);
                g.setColour (spkCol);
                g.drawEllipse (cx - coneR, cy - coneR, coneR * 2.0f, coneR * 2.0f, std::max (0.7f, 0.95f * s));
                const float capR = coneR * 0.38f;
                g.fillEllipse (cx - capR, cy - capR, capR * 2.0f, capR * 2.0f);
            }

            auto textRect = r.withLeft (iconBox.getRight() + std::max (5.0f, 8.0f * s)).withTrimmedRight (4.0f * s);
            g.setColour (selected ? owner.readableAccentColour (accentCol) : colour::text);
            g.setFont (font (std::clamp (12.5f * s, 8.8f, 15.0f), Weight::semibold));
            g.drawText (getButtonText(), textRect, juce::Justification::centredLeft, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrAmpView& owner;
        int cabIdx = 0;
        bool selected = false;
    };

    // =========================================================================
    // User IR slot button (Slot A / B load/relink + inline clear X zone)
    // =========================================================================
    struct MrAmpView::IrSlotButton final : public juce::Component, public juce::SettableTooltipClient
    {
        IrSlotButton (MrAmpView& o, bool isB) : owner (o), slotB (isB)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (isB ? "User IR Slot B" : "User IR Slot A");
        }

        void setSlotState (const juce::String& displayName, bool hasPath, bool missing)
        {
            labelText = displayName;
            loaded = hasPath;
            isMissing = missing;
            repaint();
        }

        [[nodiscard]] juce::Rectangle<float> clearButtonArea() const noexcept
        {
            const auto r = getLocalBounds().toFloat();
            const float cw = std::min (22.0f, r.getHeight());
            return { r.getRight() - cw - 2.0f, r.getY() + 2.0f, cw, r.getHeight() - 4.0f };
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (5.0f * s, 3.0f, 7.0f);
            const juce::Colour bg = hovered ? colour::controlHover : colour::raised;
            const juce::Colour border = hasKeyboardFocus (false)
                ? colour::accent
                : (isMissing ? colour::warning : owner.controlStrokeColour());

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const juce::String prefix = slotB ? "B  " : "A  ";
            auto textArea = r.reduced (std::max (5.0f, 7.0f * s), 0.0f);
            if (loaded)
                textArea.removeFromRight (clearButtonArea().getWidth() + 2.0f);

            g.setColour (isMissing ? colour::warning : colour::text);
            g.setFont (font (std::clamp (11.8f * s, 8.5f, 14.0f), Weight::semibold));
            g.drawText (prefix + labelText, textArea, juce::Justification::centredLeft, true);

            if (loaded)
            {
                const auto ca = clearButtonArea();
                if (clearHovered)
                {
                    g.setColour (colour::controlDown);
                    g.fillRoundedRectangle (ca, 3.0f);
                }
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (12.5f * s, 9.0f, 14.5f), Weight::semibold));
                g.drawText ("X", ca, juce::Justification::centred, false);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const bool nextClear = loaded && clearButtonArea().contains (e.position);
            if (nextClear != clearHovered || ! hovered)
            {
                hovered = true;
                clearHovered = nextClear;
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hovered = false;
            clearHovered = false;
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! getLocalBounds().contains (e.getPosition()))
                return;
            if (loaded && clearButtonArea().contains (e.position))
            {
                if (onClear) onClear();
            }
            else if (onBrowse)
            {
                onBrowse();
            }
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onBrowse) onBrowse();
                return true;
            }
            if ((k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) && loaded)
            {
                if (onClear) onClear();
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        std::function<void()> onBrowse;
        std::function<void()> onClear;

        MrAmpView& owner;
        bool slotB = false;
        bool loaded = false;
        bool isMissing = false;
        bool hovered = false;
        bool clearHovered = false;
        juce::String labelText { "Load WAV" };
    };

    // =========================================================================
    // Custom horizontal User IR Blend / Trim slider (matches SVG track + thumb)
    // =========================================================================
    struct MrAmpView::IrLinearSlider final : public juce::Component, public juce::SettableTooltipClient
    {
        IrLinearSlider (MrAmpView& o, int pIdx, float minV, float maxV, float defV)
            : owner (o), paramIndex (pIdx), minVal (minV), maxVal (maxV), defVal (defV), currentVal (defV)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        }

        void setValue (float v)
        {
            const float clamped = std::clamp (v, minVal, maxVal);
            if (std::abs (clamped - currentVal) > 1.0e-5f)
            {
                currentVal = clamped;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float thumbR = std::clamp (5.5f * s, 3.8f, 7.5f);
            const float x0 = r.getX() + thumbR + 1.0f;
            const float x1 = r.getRight() - thumbR - 1.0f;
            const float cy = r.getCentreY();
            const float frac = (maxVal > minVal) ? std::clamp ((currentVal - minVal) / (maxVal - minVal), 0.0f, 1.0f) : 0.0f;
            const float thumbX = x0 + frac * std::max (1.0f, x1 - x0);
            const float trackH = std::max (2.5f, 4.0f * s);

            g.setColour (colour::lineStrong);
            g.drawLine (x0, cy, x1, cy, trackH);

            g.setColour (owner.activeAccentColour());
            g.drawLine (x0, cy, thumbX, cy, trackH);

            g.setColour (colour::text);
            g.fillEllipse (thumbX - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (thumbX - thumbR, cy - thumbR, thumbR * 2.0f, thumbR * 2.0f, 1.1f);

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.4f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;
            dragging = true;
            dragStartX = e.position.x;
            dragStartVal = currentVal;
            owner.studio.checkpoint();
            owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                            owner.channel(), owner.effectId,
                                            kParamIds[static_cast<size_t> (paramIndex)], true);
            if (! e.mods.isShiftDown())
                updateFromMouseX (e.position.x);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            if (e.mods.isShiftDown())
            {
                const float w = std::max (20.0f, static_cast<float> (getWidth()) - 14.0f);
                const float deltaFrac = (e.position.x - dragStartX) / (w * 6.0f);
                const float next = std::clamp (dragStartVal + deltaFrac * (maxVal - minVal), minVal, maxVal);
                currentVal = next;
                owner.writeParam (paramIndex, next, false);
                repaint();
            }
            else
            {
                updateFromMouseX (e.position.x);
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (! dragging)
                return;
            dragging = false;
            owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                            owner.channel(), owner.effectId,
                                            kParamIds[static_cast<size_t> (paramIndex)], false);
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            currentVal = defVal;
            owner.writeParam (paramIndex, defVal, true);
            repaint();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            const float baseStep = (paramIndex == dsp::mrAmp::irBlendIndex) ? 0.02f : 0.5f;
            const float step = k.getModifiers().isShiftDown() ? (baseStep * 0.2f) : baseStep;
            if (k == juce::KeyPress::leftKey || k == juce::KeyPress::downKey)
            {
                owner.nudgeParam (paramIndex, -step);
                return true;
            }
            if (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey)
            {
                owner.nudgeParam (paramIndex, step);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.writeParam (paramIndex, minVal, true);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.writeParam (paramIndex, maxVal, true);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void updateFromMouseX (float mx)
        {
            const float thumbR = 6.0f;
            const float x0 = thumbR;
            const float x1 = std::max (x0 + 1.0f, static_cast<float> (getWidth()) - thumbR);
            const float frac = std::clamp ((mx - x0) / (x1 - x0), 0.0f, 1.0f);
            const float next = minVal + frac * (maxVal - minVal);
            currentVal = next;
            owner.writeParam (paramIndex, next, false);
            repaint();
        }

        MrAmpView& owner;
        int paramIndex = 0;
        float minVal = 0.0f, maxVal = 1.0f, defVal = 0.5f, currentVal = 0.5f;
        bool dragging = false;
        float dragStartX = 0.0f;
        float dragStartVal = 0.5f;
    };

    // =========================================================================
    // Clickable editable numerical readout below each lower-deck knob
    // =========================================================================
    struct MrAmpView::ReadoutButton final : public juce::Button
    {
        ReadoutButton (MrAmpView& o, int slotIndex)
            : juce::Button (juce::String (kKnobLabels[static_cast<size_t> (slotIndex)]) + " value"),
              owner (o), knobSlot (slotIndex)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::IBeamCursor);
            setTitle (juce::String (kKnobLabels[static_cast<size_t> (slotIndex)]) + " value");
            setTooltip ("Click or press Enter to type an exact value");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (4.5f * s, 2.5f, 6.5f);

            if (highlighted || down || hasKeyboardFocus (false))
            {
                g.setColour (down ? colour::controlDown : colour::canvas.withAlpha (0.85f));
                g.fillRoundedRectangle (r, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
                g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.5f : 1.0f);
            }

            const juce::Colour baseCol = owner.semanticColourForKnob (knobSlot);
            g.setColour (owner.readableAccentColour (baseCol));
            g.setFont (monoFont (std::clamp (13.0f * s, 9.0f, 15.5f)));
            g.drawText (getButtonText(), r.reduced (2.0f, 0.0f), juce::Justification::centred, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrAmpView& owner;
        int knobSlot = 0;
    };

    // =========================================================================
    // Footer Help button (opens non-modal in-editor Help overlay)
    // =========================================================================
    struct MrAmpView::HelpPillButton final : public juce::Button
    {
        explicit HelpPillButton (MrAmpView& o) : juce::Button ("Help"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Mr Amp help guide");
            setTooltip ("Open Mr Amp control guide (F1)");
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const bool active = owner.isHelpOverlayOpen();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);

            g.setColour (active ? colour::accent
                                : (down ? colour::controlDown
                                        : highlighted ? colour::controlHover : colour::control));
            g.fillRoundedRectangle (r, rad);
            g.setColour (active || hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const juce::Colour fg = active ? colour::onAccent : colour::text;
            auto inner = r.reduced (std::max (5.0f, 6.0f * s), 1.0f);
            const float iconSz = std::clamp (r.getHeight() * 0.48f, 10.0f, 15.0f);
            const auto icBox = inner.removeFromLeft (iconSz).withSizeKeepingCentre (iconSz, iconSz);
            // Info circle vector icon (Tabler info-circle outline)
            g.setColour (fg);
            g.drawEllipse (icBox.reduced (1.0f), std::max (1.2f, 1.5f * s));
            g.fillEllipse (icBox.getCentreX() - 0.9f, icBox.getY() + iconSz * 0.25f, 1.8f, 1.8f);
            g.drawLine (icBox.getCentreX(), icBox.getY() + iconSz * 0.46f,
                        icBox.getCentreX(), icBox.getBottom() - iconSz * 0.24f, std::max (1.2f, 1.5f * s));

            inner.removeFromLeft (4.0f);
            g.setFont (font (std::clamp (12.2f * s, 9.0f, 14.0f), Weight::semibold));
            g.drawText ("Help", inner, juce::Justification::centredLeft, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrAmpView& owner;
    };

    // =========================================================================
    // Non-modal in-editor Help overlay (headless-Linux CI safe, zero DialogWindow)
    // =========================================================================
    struct MrAmpView::HelpOverlay final : public juce::Component
    {
        explicit HelpOverlay (MrAmpView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr Amp control guide");

            closeBtn.setTooltip ("Close help guide (Esc)");
            closeBtn.onClick = [this] { owner.setHelpOverlayOpen (false); };
            addAndMakeVisible (closeBtn);

            if (const auto* g = guides::find ("mr-amp"))
            {
                content = std::make_unique<HelpContent> (*g);
                addAndMakeVisible (*content);
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 12.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 12.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
            g.drawText ("Mr Amp - Control Guide", hdr.withTrimmedRight (80), juce::Justification::centredLeft, true);

            g.setColour (colour::hairline);
            g.fillRect (12, 44, getWidth() - 24, 1);

            if (content == nullptr)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::body));
                g.drawText ("Mr Amp guide is unavailable in this build.",
                            getLocalBounds().reduced (20).withTrimmedTop (50),
                            juce::Justification::topLeft, true);
            }
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            if (content != nullptr)
                content->setBounds (getLocalBounds().reduced (12, 10).withTrimmedTop (40));
        }

        void lookAndFeelChanged() override
        {
            if (content != nullptr)
                content->lookAndFeelChanged();
            repaint();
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

        MrAmpView& owner;
        juce::TextButton closeBtn { "Close" };
        std::unique_ptr<HelpContent> content;
    };

    // =========================================================================
    // Interactive Response & Live Spectrum Canvas (left upper deck plot box)
    // =========================================================================
    struct MrAmpView::ResponseSpectrumCanvas final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResponseSpectrumCanvas (MrAmpView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Tone and cabinet response graph with live spectrum");
            setTooltip ("Drag the 3 pink handles vertically to adjust Bass (115 Hz), Mid (580 Hz), and Treble (2.6 kHz). Shift for fine control, double-click to reset to 5.0.");
        }

        [[nodiscard]] juce::Rectangle<float> interiorRect() const noexcept
        {
            // Canvas bounds match logical (21, 122, 575, 206); interior is (60, 136, 496, 162)
            const float w = static_cast<float> (getWidth());
            const float h = static_cast<float> (getHeight());
            const float sx = w / 575.0f;
            const float sy = h / 206.0f;
            return { (60.0f - 21.0f) * sx, (136.0f - 122.0f) * sy, 496.0f * sx, 162.0f * sy };
        }

        [[nodiscard]] juce::Point<float> nodeLocalPos (int idx) const noexcept
        {
            const auto inter = interiorRect();
            const double hz = kToneNodeFreqs[static_cast<size_t> (std::clamp (idx, 0, 2))];
            const double normX = std::log10 (hz / 20.0) / 3.0;
            const double gainDb = owner.currentResponseDbAtHz (hz);
            const double normY = (18.0 - std::clamp (gainDb, -18.0, 18.0)) / 36.0;
            return { inter.getX() + static_cast<float> (normX) * inter.getWidth(),
                     inter.getY() + static_cast<float> (normY) * inter.getHeight() };
        }

        int hitTestNode (juce::Point<float> p) const noexcept
        {
            const float hitRadius = std::max (13.0f, 16.0f * owner.currentScale());
            int best = -1;
            float bestDist = hitRadius;
            for (int i = 0; i < 3; ++i)
            {
                const float d = p.getDistanceFrom (nodeLocalPos (i));
                if (d <= bestDist)
                {
                    bestDist = d;
                    best = i;
                }
            }
            return best;
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = owner.currentScale();
            const float rad = std::clamp (6.0f * s, 3.0f, 8.0f);
            const auto inter = interiorRect();
            const auto& lk = currentLook();

            // Plot inset container
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : owner.cardHairlineColour());
            g.drawRoundedRectangle (r.reduced (0.5f), rad, hasKeyboardFocus (false) ? 1.5f : 1.0f);

            // Grid lines (cached static paths rebuilt only on resize)
            const auto bg = owner.computeBodyGeometry();
            if (owner.cachedGridW != getWidth() || owner.cachedGridH != getHeight())
                owner.rebuildStaticGridCache (bg);
            if (owner.responseCacheDirty)
                owner.rebuildResponseCache (bg);

            g.setColour (colour::canvas.interpolatedWith (colour::text, lk.dark ? 0.062f : 0.075f));
            g.strokePath (owner.cachedMinorGrid, juce::PathStrokeType (1.0f));
            g.setColour (colour::canvas.interpolatedWith (colour::text, lk.dark ? 0.145f : 0.145f));
            g.strokePath (owner.cachedMajorGrid, juce::PathStrokeType (1.0f));
            g.setColour (colour::canvas.interpolatedWith (colour::text, lk.dark ? 0.32f : 0.34f));
            g.strokePath (owner.cachedZeroLine, juce::PathStrokeType (1.35f));

            // Left dB scale labels (+18, +12, 0, -12, -18) and right dBFS scale labels (0, -30, -60, -90)
            const float scaleFontSz = std::clamp (10.8f * s, 7.8f, 13.0f);
            g.setFont (font (scaleFontSz, Weight::medium));
            for (int i = 0; i <= 6; ++i)
            {
                const float y = inter.getY() + static_cast<float> (i) * (inter.getHeight() / 6.0f);
                if (i == 0 || i == 1 || i == 3 || i == 5 || i == 6)
                {
                    const int dbVal = 18 - i * 6;
                    const juce::String lbl = (dbVal > 0 ? "+" : "") + juce::String (dbVal);
                    g.setColour (colour::textDim);
                    g.drawText (lbl, juce::Rectangle<float> (2.0f, y - 7.0f * s, inter.getX() - 8.0f * s, 14.0f * s),
                                juce::Justification::centredRight, false);
                }
                if ((i % 2) == 0)
                {
                    const int dbfsVal = -15 * i;
                    g.setColour (colour::textDim);
                    g.drawText (juce::String (dbfsVal),
                                juce::Rectangle<float> (inter.getRight() + 6.0f * s, y - 7.0f * s,
                                                        r.getWidth() - inter.getRight() - 8.0f * s, 14.0f * s),
                                juce::Justification::centredLeft, false);
                }
            }

            // Bottom axis units (dB on left, dBFS on right) & log frequency ticks
            const float botY = inter.getBottom() + std::max (2.0f, 3.0f * s);
            const float botH = std::max (12.0f, r.getBottom() - botY - 1.0f);
            g.setFont (font (std::clamp (9.8f * s, 7.5f, 12.0f), Weight::semibold));
            g.setColour (owner.pinkReadableColour());
            g.drawText ("dB", juce::Rectangle<float> (2.0f, botY, inter.getX() - 8.0f * s, botH),
                        juce::Justification::centredRight, false);
            g.setColour (owner.spectrumHotColour());
            g.drawText ("dBFS", juce::Rectangle<float> (inter.getRight() + 4.0f * s, botY,
                                                        r.getWidth() - inter.getRight() - 6.0f * s, botH),
                        juce::Justification::centredLeft, false);

            g.setFont (font (std::clamp (11.2f * s, 8.0f, 13.5f), Weight::medium));
            g.setColour (colour::textDim);
            constexpr std::array<std::pair<double, const char*>, 10> freqTicks {{
                { 20.0, "20" }, { 50.0, "50" }, { 100.0, "100" }, { 200.0, "200" }, { 500.0, "500" },
                { 1000.0, "1k" }, { 2000.0, "2k" }, { 5000.0, "5k" }, { 10000.0, "10k" }, { 20000.0, "20k" }
            }};
            for (const auto& [hz, lbl] : freqTicks)
            {
                const double norm = std::log10 (hz / 20.0) / 3.0;
                const float x = inter.getX() + static_cast<float> (norm) * inter.getWidth();
                if (hz == 20.0)
                    g.drawText (lbl, juce::Rectangle<float> (x, botY, 26.0f * s, botH), juce::Justification::centredLeft, false);
                else if (hz == 20000.0)
                    g.drawText (lbl, juce::Rectangle<float> (x - 28.0f * s, botY, 28.0f * s, botH), juce::Justification::centredRight, false);
                else
                    g.drawText (lbl, juce::Rectangle<float> (x - 18.0f * s, botY, 36.0f * s, botH), juce::Justification::centred, false);
            }

            // Clipped curve & spectrum interior
            owner.paintCabinetCurve (g, inter, s);

            // 4. Three pink vertical draggable tone handles (Bass 115 Hz, Mid 580 Hz, Treble 2.6 kHz)
            const juce::Colour pink = owner.pinkColour();
            const juce::Colour specHighlight = pink.interpolatedWith (colour::text, lk.dark ? 0.72f : 0.40f);
            for (int i = 0; i < 3; ++i)
            {
                const auto pt = nodeLocalPos (i);
                const bool isHovered = (hoveredNode == i);
                const bool isDragged = (owner.activeDragNode == i);
                const bool isFocused = (hasKeyboardFocus (false) && owner.focusedNode == i);
                const float haloR = (isDragged || isHovered ? 10.5f : 8.6f) * s;
                const float dotR = (isDragged ? 6.4f : 5.6f) * s;

                g.setColour (colour::canvas.interpolatedWith (pink, isDragged ? 0.42f : 0.28f));
                g.fillEllipse (pt.x - haloR, pt.y - haloR, haloR * 2.0f, haloR * 2.0f);

                if (isFocused)
                {
                    g.setColour (colour::accent);
                    g.drawEllipse (pt.x - haloR - 1.5f, pt.y - haloR - 1.5f, (haloR + 1.5f) * 2.0f, (haloR + 1.5f) * 2.0f, 1.6f);
                }

                g.setColour (pink);
                g.fillEllipse (pt.x - dotR, pt.y - dotR, dotR * 2.0f, dotR * 2.0f);
                g.setColour (colour::canvas);
                g.drawEllipse (pt.x - dotR, pt.y - dotR, dotR * 2.0f, dotR * 2.0f, std::max (1.2f, 1.85f * s));

                const float hiR = std::max (1.0f, 1.5f * s);
                g.setColour (specHighlight);
                g.fillEllipse (pt.x - 1.0f * s - hiR, pt.y - 1.0f * s - hiR, hiR * 2.0f, hiR * 2.0f);

                // Show actual control value badge while dragging (since curve height reflects other filters too)
                if (isDragged)
                {
                    const int pIdx = kToneNodeParamIndices[static_cast<size_t> (i)];
                    const juce::String badgeText = juce::String (kToneNodeNames[static_cast<size_t> (i)]) + " "
                                                 + juce::String (owner.cachedParams[static_cast<size_t> (pIdx)], 1);
                    const float bw = std::max (58.0f, 68.0f * s);
                    const float bh = std::max (17.0f, 20.0f * s);
                    const float bx = std::clamp (pt.x - bw * 0.5f, inter.getX() + 4.0f, inter.getRight() - bw - 4.0f);
                    const float by = (pt.y - bh - 12.0f * s >= inter.getY() + 2.0f)
                                         ? (pt.y - bh - 12.0f * s)
                                         : (pt.y + 12.0f * s);
                    const auto pill = juce::Rectangle<float> (bx, by, bw, bh);
                    g.setColour (colour::panel.withAlpha (0.94f));
                    g.fillRoundedRectangle (pill, 4.0f * s);
                    g.setColour (pink);
                    g.drawRoundedRectangle (pill, 4.0f * s, 1.1f);
                    g.setColour (colour::text);
                    g.setFont (monoFont (std::clamp (10.5f * s, 8.5f, 12.5f)));
                    g.drawText (badgeText, pill, juce::Justification::centred, false);
                }
            }

            // 5. Honest inline status badges inside graph corner (bypassed reference / empty User IR)
            const bool cabOff = owner.cachedParams[dsp::mrAmp::cabBypassIndex] >= 0.5f;
            const bool userIr = owner.cachedParams[dsp::mrAmp::cabModeIndex] >= 0.5f;
            if (owner.bypassed)
            {
                const auto tag = juce::Rectangle<float> (inter.getRight() - 140.0f * s, inter.getY() + 4.0f * s,
                                                         134.0f * s, 18.0f * s);
                g.setColour (colour::panel.withAlpha (0.88f));
                g.fillRoundedRectangle (tag, 4.0f * s);
                g.setColour (colour::line);
                g.drawRoundedRectangle (tag, 4.0f * s, 1.0f);
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (9.8f * s, 7.8f, 11.5f), Weight::semibold));
                g.drawText ("BYPASSED - REF CURVE", tag, juce::Justification::centred, true);
            }
            else if (userIr && ! cabOff && ! owner.hasLoadedUserIrForDisplay())
            {
                const auto tag = juce::Rectangle<float> (inter.getRight() - 166.0f * s, inter.getBottom() - 22.0f * s,
                                                         160.0f * s, 18.0f * s);
                g.setColour (colour::panel.withAlpha (0.86f));
                g.fillRoundedRectangle (tag, 4.0f * s);
                g.setColour (colour::line);
                g.drawRoundedRectangle (tag, 4.0f * s, 1.0f);
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (9.8f * s, 7.8f, 11.5f), Weight::medium));
                g.drawText ("No IR loaded - Tone only", tag, juce::Justification::centred, true);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int hit = hitTestNode (e.position);
            if (hit != hoveredNode)
            {
                hoveredNode = hit;
                setMouseCursor (hit >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoveredNode >= 0)
            {
                hoveredNode = -1;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.mouseDown (e.getEventRelativeTo (&owner));
                return;
            }
            const int hit = hitTestNode (e.position);
            if (hit < 0)
                return;
            owner.focusedNode = hit;
            dragStartY = e.position.y;
            owner.beginNodeDrag (hit);
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! owner.isNodeGestureActive())
                return;
            const auto inter = interiorRect();
            const float pxPerDb = std::max (1.0f, inter.getHeight() / 36.0f);
            const float deltaDb = (dragStartY - e.position.y) / pxPerDb;
            owner.updateNodeDragDeltaDb (deltaDb, e.mods.isShiftDown());
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (owner.isNodeGestureActive())
                owner.endNodeDrag();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const int hit = hitTestNode (e.position);
            if (hit < 0)
                return;
            const int pIdx = kToneNodeParamIndices[static_cast<size_t> (hit)];
            owner.writeParam (pIdx, 5.0f, true);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::leftKey)
            {
                owner.focusedNode = (owner.focusedNode + 2) % 3;
                repaint();
                return true;
            }
            if (k == juce::KeyPress::rightKey)
            {
                owner.focusedNode = (owner.focusedNode + 1) % 3;
                repaint();
                return true;
            }
            const int pIdx = kToneNodeParamIndices[static_cast<size_t> (std::clamp (owner.focusedNode, 0, 2))];
            const float step = k.getModifiers().isShiftDown() ? 0.1f : 0.5f;
            if (k == juce::KeyPress::upKey)
            {
                owner.nudgeParam (pIdx, step);
                return true;
            }
            if (k == juce::KeyPress::downKey)
            {
                owner.nudgeParam (pIdx, -step);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.writeParam (pIdx, 0.0f, true);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.writeParam (pIdx, 10.0f, true);
                return true;
            }
            if (k == juce::KeyPress::returnKey)
            {
                owner.writeParam (pIdx, 5.0f, true);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrAmpView& owner;
        int hoveredNode = -1;
        float dragStartY = 0.0f;
    };

    // =========================================================================
    // Static scale persistence & pure DSP / coordinate / formatting helpers
    // =========================================================================
    float MrAmpView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrAmpDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrAmpView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrAmpDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrAmpView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrAmpDefaultScale);
        props.saveIfNeeded();
    }

    double MrAmpView::computeToneStackMagnitudeDb (double freqHz,
                                                   float bass,
                                                   float mid,
                                                   float treble,
                                                   float presence,
                                                   double sampleRate) noexcept
    {
        const double sr = std::max (8000.0, sampleRate);
        const double nyqSafe = sr * 0.45;
        const double bassDb = (static_cast<double> (std::clamp (bass, 0.0f, 10.0f)) - 5.0) * 1.8;
        const double midDb = (static_cast<double> (std::clamp (mid, 0.0f, 10.0f)) - 5.0) * 1.8;
        const double trebleDb = (static_cast<double> (std::clamp (treble, 0.0f, 10.0f)) - 5.0) * 2.0;
        const double presDb = (static_cast<double> (std::clamp (presence, 0.0f, 10.0f)) - 5.0) * 1.2;

        double magSq = 1.0;
        magSq *= makeLowShelf  (sr, std::min (115.0, nyqSafe), bassDb).magnitudeSq (freqHz, sr);
        magSq *= makePeak      (sr, std::min (580.0, nyqSafe), 0.85, midDb).magnitudeSq (freqHz, sr);
        magSq *= makeHighShelf (sr, std::min (2600.0, nyqSafe), trebleDb).magnitudeSq (freqHz, sr);
        magSq *= makePeak      (sr, std::min (4200.0, nyqSafe), 1.1, presDb).magnitudeSq (freqHz, sr);
        return 10.0 * std::log10 (std::max (1.0e-12, magSq));
    }

    double MrAmpView::computeBuiltInCabMagnitudeDb (double freqHz,
                                                    int cabModelIdx,
                                                    double sampleRate) noexcept
    {
        struct CabProfile
        {
            double hpfHz, resHz, resQ, resDb, notchHz, notchQ, notchDb, biteHz, biteQ, biteDb, lpfHz, lpfQ;
        };
        static constexpr std::array<CabProfile, 4> profiles {{
            { 85.0, 125.0, 1.3, 3.5,  950.0, 1.4, -3.5, 2200.0, 1.2, 2.5, 5300.0, 0.85 },
            { 76.0, 108.0, 1.2, 3.0, 3600.0, 1.8, -3.5, 1600.0, 1.1, 3.5, 4800.0, 0.90 },
            { 68.0, 100.0, 1.4, 4.5,  460.0, 1.3, -4.5, 2500.0, 1.3, 4.0, 5050.0, 1.00 },
            { 94.0, 118.0, 1.4, 3.0,  620.0, 1.4, -4.0, 3050.0, 1.3, 3.5, 5700.0, 0.92 }
        }};

        const double sr = std::max (8000.0, sampleRate);
        const double nyqSafe = sr * 0.44;
        const auto& p = profiles[static_cast<size_t> (std::clamp (cabModelIdx, 0, 3))];

        double magSq = 1.0;
        magSq *= makeHighPass (sr, std::min (p.hpfHz, nyqSafe), 0.78).magnitudeSq (freqHz, sr);
        magSq *= makePeak     (sr, std::min (p.resHz, nyqSafe), p.resQ, p.resDb).magnitudeSq (freqHz, sr);
        magSq *= makePeak     (sr, std::min (p.notchHz, nyqSafe), p.notchQ, p.notchDb).magnitudeSq (freqHz, sr);
        magSq *= makePeak     (sr, std::min (p.biteHz, nyqSafe), p.biteQ, p.biteDb).magnitudeSq (freqHz, sr);
        magSq *= makeLowPass  (sr, std::min (p.lpfHz, nyqSafe), p.lpfQ).magnitudeSq (freqHz, sr);
        magSq *= makeLowPass  (sr, std::min (p.lpfHz * 1.12, nyqSafe), 0.72).magnitudeSq (freqHz, sr);
        return 10.0 * std::log10 (std::max (1.0e-12, magSq));
    }

    float MrAmpView::freqToGraphLogicalX (double freqHz) noexcept
    {
        const double clamped = std::clamp (freqHz, 20.0, 20000.0);
        return kGraphLeft + static_cast<float> (kGraphWidth * std::log10 (clamped / 20.0) / 3.0);
    }

    float MrAmpView::gainDbToGraphLogicalY (double gainDb) noexcept
    {
        return kGraphZeroY - 4.5f * static_cast<float> (std::clamp (gainDb, -18.0, 18.0));
    }

    float MrAmpView::spectrumDbToGraphLogicalY (double dbfs) noexcept
    {
        const double norm = std::clamp ((dbfs + 90.0) / 90.0, 0.0, 1.0);
        return kGraphBottom - static_cast<float> (kGraphHeight * norm);
    }

    int MrAmpView::fftSizeForSampleRate (double sampleRate) noexcept
    {
        const double sr = std::max (8000.0, sampleRate);
        // Equivalent ~170 ms window (8192 at 48 kHz), bounded power-of-two [2048..32768]
        const double target = sr * (8192.0 / 48000.0);
        int n = 2048;
        while (n < 32768 && static_cast<double> (n) * 1.414 < target)
            n <<= 1;
        return n;
    }

    juce::String MrAmpView::formatParamValue (int paramIndex, double value)
    {
        switch (paramIndex)
        {
            case dsp::mrAmp::modeIndex:
                return kVoicingLabels[static_cast<size_t> (std::clamp (juce::roundToInt (value), 0, 2))];
            case dsp::mrAmp::inputIndex:
            case dsp::mrAmp::outputIndex:
            case dsp::mrAmp::irTrimIndex:
                return formatDbSigned (value);
            case dsp::mrAmp::driveIndex:
            case dsp::mrAmp::irBlendIndex:
                return juce::String (juce::roundToInt (std::clamp (value, 0.0, 1.0) * 100.0)) + "%";
            case dsp::mrAmp::bassIndex:
            case dsp::mrAmp::midIndex:
            case dsp::mrAmp::trebleIndex:
            case dsp::mrAmp::presenceIndex:
                return juce::String (std::clamp (value, 0.0, 10.0), 1);
            case dsp::mrAmp::cabModelIndex:
                return kCabModelLabels[static_cast<size_t> (std::clamp (juce::roundToInt (value), 0, 3))];
            case dsp::mrAmp::cabBypassIndex:
                return value >= 0.5 ? "Cab Off" : "Cab On";
            case dsp::mrAmp::oversampleIndex:
                return value >= 0.5 ? "4x" : "1x";
            case dsp::mrAmp::cabModeIndex:
                return kCabModeLabels[static_cast<size_t> (std::clamp (juce::roundToInt (value), 0, 1))];
            case dsp::mrAmp::irAlignIndex:
                return value >= 0.5 ? "Auto" : "Manual";
            default:
                return juce::String (value, 2);
        }
    }

    std::unique_ptr<juce::Component> MrAmpView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-amp");
        if (guide == nullptr)
            return nullptr;
        auto c = std::make_unique<HelpContent> (*guide);
        c->setSize (std::max (260, width), std::max (200, height));
        return c;
    }

    // =========================================================================
    // Pure semantic Look-token colour helpers (ZERO hardcoded hex or colour constants)
    // =========================================================================
    juce::Colour MrAmpView::pinkColour() const noexcept
    {
        return colour::band7;
    }

    juce::Colour MrAmpView::pinkReadableColour() const noexcept
    {
        const auto& lk = currentLook();
        return colour::band7.interpolatedWith (colour::text, lk.dark ? 0.24f : 0.22f);
    }

    juce::Colour MrAmpView::spectrumHotColour() const noexcept
    {
        const auto& lk = currentLook();
        return colour::warning.interpolatedWith (colour::danger, lk.dark ? 0.36f : 0.34f);
    }

    juce::Colour MrAmpView::spectrumPeakColour() const noexcept
    {
        const auto& lk = currentLook();
        return colour::danger.interpolatedWith (colour::warning, lk.dark ? 0.28f : 0.20f);
    }

    juce::Colour MrAmpView::spectrumBaseColour() const noexcept
    {
        return colour::warning;
    }

    juce::Colour MrAmpView::activeAccentColour() const noexcept
    {
        return bypassed ? colour::textDim : colour::accent;
    }

    juce::Colour MrAmpView::readableAccentColour (juce::Colour base) const noexcept
    {
        const auto& lk = currentLook();
        return base.interpolatedWith (colour::text, lk.dark ? 0.20f : 0.30f);
    }

    juce::Colour MrAmpView::semanticColourForKnob (int knobSlot) const noexcept
    {
        if (bypassed)
            return colour::textDim;
        if (knobSlot == 1) // Drive
            return spectrumHotColour();
        if (knobSlot >= 2 && knobSlot <= 4) // Bass, Mid, Treble
            return pinkColour();
        return colour::accent; // Input, Presence, Output
    }

    juce::Colour MrAmpView::cardHairlineColour() const noexcept
    {
        return colour::panel.interpolatedWith (colour::text, 0.19f);
    }

    juce::Colour MrAmpView::controlStrokeColour() const noexcept
    {
        return colour::panel.interpolatedWith (colour::text, 0.27f);
    }

    // =========================================================================
    // Construction & destruction
    // =========================================================================
    MrAmpView::MrAmpView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        displayedSpecDb.fill (kSpecFloorDb);
        heldSpecDb.fill (kSpecFloorDb);
        publishedSpecDb[0].fill (kSpecFloorDb);
        publishedSpecDb[1].fill (kSpecFloorDb);
        cachedResponseDb.fill (0.0f);

        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrAmp, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (next);
        };
        chrome->onSaveDefaultScale = [] (float sc) { MrAmpView::saveDefaultScale (sc); };
        chrome->onResetDefaultScale = [this]
        {
            MrAmpView::resetDefaultScale();
            if (onScaleRequested)
                onScaleRequested (MrAmpView::defaultScale);
        };
        chrome->attachToHost();

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        auto addBodyChild = [this] (juce::Component& c) { addAndMakeVisible (c, 0); };

        // Upper-left graph & tap/Hold buttons
        tapInBtn = std::make_unique<ChoicePillButton> (*this, "In");
        tapInBtn->setTooltip ("Inspect insert input audio before Input trim (releases Hold)");
        tapInBtn->onClick = [this] { setAnalyzerTap (AnalyzerTap::input); };
        addBodyChild (*tapInBtn);

        tapOutBtn = std::make_unique<ChoicePillButton> (*this, "Out");
        tapOutBtn->setTooltip ("Inspect insert output audio after cabinet, Output trim, and bypass (releases Hold)");
        tapOutBtn->onClick = [this] { setAnalyzerTap (AnalyzerTap::output); };
        tapOutBtn->setSelectedState (true);
        addBodyChild (*tapOutBtn);

        holdBtn = std::make_unique<ChoicePillButton> (*this, "Hold");
        holdBtn->setTooltip ("Freeze the measured spectrum trace while tone edits and audio continue");
        holdBtn->onClick = [this] { setAnalyzerHold (! holdActive); };
        addBodyChild (*holdBtn);

        graphCanvas = std::make_unique<ResponseSpectrumCanvas> (*this);
        addBodyChild (*graphCanvas);

        // Upper-right amp & cabinet controls
        osSwitch = std::make_unique<CompactToggleSwitch> (*this, "4x OS");
        osSwitch->setTooltip ("Toggle 4x linear-phase oversampling (16 samples APDC) vs 1x direct (0 samples)");
        osSwitch->onClick = [this]
        {
            const float next = (cachedParams[dsp::mrAmp::oversampleIndex] >= 0.5f) ? 0.0f : 1.0f;
            writeParam (dsp::mrAmp::oversampleIndex, next, true);
        };
        addBodyChild (*osSwitch);

        const std::array<const char*, 3> voicingTips {{
            "Clean: high-headroom single-stage warm tube clean",
            "Edge: touch-sensitive dual-stage breakup and crunch",
            "Driven: tight multi-stage high-gain saturation"
        }};
        for (int i = 0; i < 3; ++i)
        {
            voicingBtns[static_cast<size_t> (i)] = std::make_unique<ChoicePillButton> (*this, kVoicingLabels[static_cast<size_t> (i)]);
            voicingBtns[static_cast<size_t> (i)]->setTooltip (voicingTips[static_cast<size_t> (i)]);
            voicingBtns[static_cast<size_t> (i)]->onClick = [this, i] { writeParam (dsp::mrAmp::modeIndex, static_cast<float> (i), true); };
            addBodyChild (*voicingBtns[static_cast<size_t> (i)]);
        }

        cabSwitch = std::make_unique<CompactToggleSwitch> (*this, "Cab");
        cabSwitch->setTooltip ("Enable or bypass speaker cabinet (amp and tone stack remain active when Cab is off)");
        cabSwitch->onClick = [this]
        {
            const bool currentlyOn = cachedParams[dsp::mrAmp::cabBypassIndex] < 0.5f;
            writeParam (dsp::mrAmp::cabBypassIndex, currentlyOn ? 1.0f : 0.0f, true);
        };
        addBodyChild (*cabSwitch);

        const std::array<const char*, 2> cabModeTips {{
            "Use one of 4 built-in minimum-phase speaker cabinet models",
            "Use User Cabinet IR A/B WAV convolution (auto-bypasses built-in cab)"
        }};
        for (int i = 0; i < 2; ++i)
        {
            cabModeBtns[static_cast<size_t> (i)] = std::make_unique<ChoicePillButton> (*this, kCabModeLabels[static_cast<size_t> (i)]);
            cabModeBtns[static_cast<size_t> (i)]->setTooltip (cabModeTips[static_cast<size_t> (i)]);
            cabModeBtns[static_cast<size_t> (i)]->onClick = [this, i] { writeParam (dsp::mrAmp::cabModeIndex, static_cast<float> (i), true); };
            addBodyChild (*cabModeBtns[static_cast<size_t> (i)]);
        }

        for (int i = 0; i < 4; ++i)
        {
            cabCards[static_cast<size_t> (i)] = std::make_unique<CabModelCard> (*this, i, kCabModelLabels[static_cast<size_t> (i)]);
            cabCards[static_cast<size_t> (i)]->setTooltip ("Select built-in cabinet model: " + juce::String (kCabModelLabels[static_cast<size_t> (i)]));
            cabCards[static_cast<size_t> (i)]->onClick = [this, i] { writeParam (dsp::mrAmp::cabModelIndex, static_cast<float> (i), true); };
            addBodyChild (*cabCards[static_cast<size_t> (i)]);
        }

        // User IR A/B controls
        irSlotABtn = std::make_unique<IrSlotButton> (*this, false);
        irSlotABtn->setTooltip ("Load or relink WAV impulse response for Slot A (click X to clear)");
        irSlotABtn->onBrowse = [this] { browseIrSlot (false); };
        irSlotABtn->onClear = [this] { clearIrSlot (false); };
        addChildComponent (*irSlotABtn, 0);

        irSlotBBtn = std::make_unique<IrSlotButton> (*this, true);
        irSlotBBtn->setTooltip ("Load or relink WAV impulse response for Slot B (click X to clear)");
        irSlotBBtn->onBrowse = [this] { browseIrSlot (true); };
        irSlotBBtn->onClear = [this] { clearIrSlot (true); };
        addChildComponent (*irSlotBBtn, 0);

        irBlendSlider = std::make_unique<IrLinearSlider> (*this, dsp::mrAmp::irBlendIndex, 0.0f, 1.0f, 0.5f);
        irBlendSlider->setTitle ("IR A/B Blend");
        irBlendSlider->setTooltip ("Blend between User IR Slot A (0%) and Slot B (100%). Shift for fine, double-click to reset.");
        addChildComponent (*irBlendSlider, 0);

        irTrimSlider = std::make_unique<IrLinearSlider> (*this, dsp::mrAmp::irTrimIndex, -18.0f, 18.0f, 0.0f);
        irTrimSlider->setTitle ("IR Output Trim");
        irTrimSlider->setTooltip ("User IR output trim (-18 to +18 dB). Shift for fine, double-click to reset.");
        addChildComponent (*irTrimSlider, 0);

        irAlignSwitch = std::make_unique<CompactToggleSwitch> (*this, "Align");
        irAlignSwitch->setTooltip ("Automatically time-align Slot B to Slot A by cross-correlation");
        irAlignSwitch->onClick = [this]
        {
            const float next = (cachedParams[dsp::mrAmp::irAlignIndex] >= 0.5f) ? 0.0f : 1.0f;
            writeParam (dsp::mrAmp::irAlignIndex, next, true);
        };
        addChildComponent (*irAlignSwitch, 0);

        // Lower 7 knobs & clickable numerical readouts
        const std::array<const char*, numKnobs> knobTips {{
            "Input DI trim (-18.0 to +18.0 dB). Drag vertically, Shift for fine, double-click to reset.",
            "Preamp saturation drive (0% to 100%). Drag vertically, Shift for fine, double-click to reset.",
            "Tone stack Bass low shelf at 115 Hz (0.0 to 10.0, 5.0 neutral). Linked to left pink graph handle.",
            "Tone stack Mid bell at 580 Hz (0.0 to 10.0, 5.0 neutral). Linked to middle pink graph handle.",
            "Tone stack Treble high shelf at 2.6 kHz (0.0 to 10.0, 5.0 neutral). Linked to right pink graph handle.",
            "Power-amp Presence bell at 4.2 kHz (0.0 to 10.0, 5.0 neutral).",
            "Post-cabinet output trim (-24.0 to +12.0 dB). Drag vertically, Shift for fine, double-click to reset."
        }};
        for (int slot = 0; slot < numKnobs; ++slot)
        {
            auto& knob = knobs[static_cast<size_t> (slot)];
            const int pIdx = kKnobParamIndices[static_cast<size_t> (slot)];
            knob.setLookAndFeel (knobLnf.get());
            knob.setRotaryParameters (kKnobStartRad, kKnobEndRad, true);
            knob.getProperties().set ("ampKnobSlot", slot);
            knob.setTitle (kKnobLabels[static_cast<size_t> (slot)]);
            knob.setTooltip (knobTips[static_cast<size_t> (slot)]);
            wireKnob (knob, pIdx);
            addBodyChild (knob);

            auto rb = std::make_unique<ReadoutButton> (*this, slot);
            rb->onClick = [this, pIdx, slot] { openInlineEditor (pIdx, *readouts[static_cast<size_t> (slot)]); };
            addBodyChild (*rb);
            readouts[static_cast<size_t> (slot)] = std::move (rb);
        }

        // Footer Help button & non-modal Help overlay
        helpBtn = std::make_unique<HelpPillButton> (*this);
        helpBtn->onClick = [this] { setHelpOverlayOpen (! isHelpOverlayOpen()); };
        addBodyChild (*helpBtn);

        helpOverlay = std::make_unique<HelpOverlay> (*this);
        helpOverlay->setVisible (false);
        addChildComponent (*helpOverlay);

        // Logical keyboard focus order
        tapInBtn->setExplicitFocusOrder (10);
        tapOutBtn->setExplicitFocusOrder (11);
        holdBtn->setExplicitFocusOrder (12);
        graphCanvas->setExplicitFocusOrder (13);
        osSwitch->setExplicitFocusOrder (20);
        for (int i = 0; i < 3; ++i) voicingBtns[static_cast<size_t> (i)]->setExplicitFocusOrder (21 + i);
        cabSwitch->setExplicitFocusOrder (24);
        for (int i = 0; i < 2; ++i) cabModeBtns[static_cast<size_t> (i)]->setExplicitFocusOrder (25 + i);
        for (int i = 0; i < 4; ++i) cabCards[static_cast<size_t> (i)]->setExplicitFocusOrder (27 + i);
        irSlotABtn->setExplicitFocusOrder (31);
        irSlotBBtn->setExplicitFocusOrder (32);
        irBlendSlider->setExplicitFocusOrder (33);
        irTrimSlider->setExplicitFocusOrder (34);
        irAlignSwitch->setExplicitFocusOrder (35);
        for (int i = 0; i < numKnobs; ++i)
        {
            knobs[static_cast<size_t> (i)].setExplicitFocusOrder (40 + i * 2);
            readouts[static_cast<size_t> (i)]->setExplicitFocusOrder (41 + i * 2);
        }
        helpBtn->setExplicitFocusOrder (60);

        setSize (baseWidth, baseHeight);
        studio.addListener (this);
        refresh();

        // Start off-audio-thread analyzer worker
        analyzerWorker = std::thread ([this] { runAnalyzerWorkerLoop(); });
        updateAnalyzerTimerRate();
    }

    MrAmpView::~MrAmpView()
    {
        stopTimer();
        workerStop.store (true, std::memory_order_release);
        if (analyzerWorker.joinable())
            analyzerWorker.join();

        studio.removeListener (this);
        dismissInlineEditor();
        for (auto& k : knobs)
            k.setLookAndFeel (nullptr);
    }

    // =========================================================================
    // Model & parameter plumbing
    // =========================================================================
    model::Effect* MrAmpView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrAmpView::effect() const { return studio.project().findEffect (effectId); }

    int MrAmpView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    double MrAmpView::hostSampleRate() const noexcept
    {
        const double tapSr = tapSampleRate.load (std::memory_order_relaxed);
        if (liveTapConnected.load (std::memory_order_acquire) && tapSr >= 8000.0)
            return tapSr;
        const double sr = studio.player().sampleRateInUse();
        return sr >= 8000.0 ? sr : 48000.0;
    }

    float MrAmpView::readParam (int paramIndex) const
    {
        const size_t idx = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        if (const auto* e = effect())
            if (const auto it = e->params.find (kParamIds[idx]); it != e->params.end())
                return std::clamp (it->second, kParamMin[idx], kParamMax[idx]);
        return kParamDefault[idx];
    }

    void MrAmpView::writeParam (int paramIndex, float value, bool checkpoint)
    {
        const size_t idx = static_cast<size_t> (std::clamp (paramIndex, 0, numParams - 1));
        const float clamped = std::clamp (value, kParamMin[idx], kParamMax[idx]);
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            e->params[kParamIds[idx]] = clamped;
        studio.changed();
    }

    void MrAmpView::nudgeParam (int paramIndex, float delta)
    {
        writeParam (paramIndex, readParam (paramIndex) + delta, true);
    }

    void MrAmpView::wireKnob (ui::Knob& knob, int paramIndex)
    {
        const char* paramId = kParamIds[static_cast<size_t> (paramIndex)];
        knob.onDragStart = [this, paramId]
        {
            dismissInlineEditor();
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramIndex]
        {
            writeParam (paramIndex, static_cast<float> (knob.getValue()), false);
        };
    }

    bool MrAmpView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= numParams)
            return false;
        const auto parsed = parseParamText (paramIndex, text);
        if (! parsed.has_value())
            return false;
        writeParam (paramIndex, *parsed, true);
        return true;
    }

    void MrAmpView::openInlineEditor (int paramIndex, juce::Component& target)
    {
        dismissInlineEditor();
        inlineEditorParam = paramIndex;
        auto ed = std::make_unique<juce::TextEditor> ("ampValueEditor");
        ed->setJustification (juce::Justification::centred);
        ed->setFont (monoFont (std::clamp (12.0f * currentScale(), 9.0f, 14.0f)));
        ed->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
        ed->setColour (juce::TextEditor::textColourId, colour::text);
        ed->setColour (juce::TextEditor::outlineColourId, colour::accent);
        ed->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
        ed->setText (formatParamValue (paramIndex, cachedParams[static_cast<size_t> (paramIndex)]), false);
        ed->selectAll();
        ed->setBounds (target.getBounds().expanded (4, 2));

        ed->onReturnKey = [this]
        {
            if (inlineEditor != nullptr && inlineEditorParam >= 0)
                (void) commitValueText (inlineEditorParam, inlineEditor->getText());
            dismissInlineEditor();
        };
        ed->onEscapeKey = [this] { dismissInlineEditor(); };
        ed->onFocusLost = [this]
        {
            if (inlineEditor != nullptr && inlineEditorParam >= 0)
                (void) commitValueText (inlineEditorParam, inlineEditor->getText());
            dismissInlineEditor();
        };
        inlineEditor = std::move (ed);
        addAndMakeVisible (*inlineEditor);
        inlineEditor->grabKeyboardFocus();
    }

    void MrAmpView::dismissInlineEditor()
    {
        if (inlineEditor != nullptr)
        {
            inlineEditor->onFocusLost = nullptr;
            inlineEditor->onReturnKey = nullptr;
            inlineEditor->onEscapeKey = nullptr;
            removeChildComponent (inlineEditor.get());
            inlineEditor.reset();
        }
        inlineEditorParam = -1;
    }

    void MrAmpView::browseIrSlot (bool slotB)
    {
        const auto title = slotB ? "Load Cabinet IR - Slot B (WAV)" : "Load Cabinet IR - Slot A (WAV)";
        irChooser = std::make_unique<juce::FileChooser> (title, studio.userLibraryFolder(), "*.wav");
        irChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                [safe = juce::Component::SafePointer<MrAmpView> (this), slotB] (const juce::FileChooser& fc)
                                {
                                    if (safe == nullptr)
                                        return;
                                    const auto f = fc.getResult();
                                    if (! f.existsAsFile())
                                        return;
                                    const auto path = f.getFullPathName().toStdString();
                                    if (safe->effect() == nullptr)
                                        return;
                                    safe->studio.checkpoint();
                                    if (auto* e = safe->effect())
                                    {
                                        if (slotB)
                                            e->irPathB = path;
                                        else
                                            e->irPathA = path;
                                        e->params["cabMode"] = 1.0f;
                                        e->params["cabBypass"] = 0.0f;
                                    }
                                    safe->studio.changed();
                                    safe->studio.setMessage ("Loaded Cabinet IR " + juce::String (slotB ? "B: " : "A: ") + f.getFileName());
                                });
    }

    void MrAmpView::clearIrSlot (bool slotB)
    {
        if (effect() == nullptr)
            return;
        studio.checkpoint();
        if (auto* e = effect())
        {
            if (slotB)
                e->irPathB.clear();
            else
                e->irPathA.clear();
        }
        studio.changed();
    }

    // =========================================================================
    // Graph vertical handle drag gestures (single undo + automation gesture)
    // =========================================================================
    void MrAmpView::beginNodeDrag (int nodeIndex)
    {
        if (nodeIndex < 0 || nodeIndex > 2)
            return;
        dismissInlineEditor();
        activeDragNode = nodeIndex;
        nodeGestureActive = true;
        nodeGestureChannel = channel();
        const int pIdx = kToneNodeParamIndices[static_cast<size_t> (nodeIndex)];
        nodeDragStartValue = readParam (pIdx);
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam,
                                  nodeGestureChannel, effectId,
                                  kParamIds[static_cast<size_t> (pIdx)], true);
        if (graphCanvas != nullptr)
            graphCanvas->repaint();
    }

    void MrAmpView::updateNodeDragDeltaDb (float deltaDb, bool fine)
    {
        if (! nodeGestureActive || activeDragNode < 0 || activeDragNode > 2)
            return;
        const size_t nIdx = static_cast<size_t> (activeDragNode);
        const int pIdx = kToneNodeParamIndices[nIdx];
        const float scaleDiv = fine ? (kToneNodeDbPerUnit[nIdx] * 6.0f) : kToneNodeDbPerUnit[nIdx];
        const float nextVal = std::clamp (nodeDragStartValue + deltaDb / scaleDiv, 0.0f, 10.0f);
        writeParam (pIdx, nextVal, false);
    }

    void MrAmpView::endNodeDrag()
    {
        if (! nodeGestureActive)
            return;
        const int nodeIdx = activeDragNode;
        nodeGestureActive = false;
        activeDragNode = -1;
        if (nodeIdx >= 0 && nodeIdx <= 2)
        {
            const int pIdx = kToneNodeParamIndices[static_cast<size_t> (nodeIdx)];
            studio.automationGesture (model::AutomationTarget::effectParam,
                                      nodeGestureChannel, effectId,
                                      kParamIds[static_cast<size_t> (pIdx)], false);
        }
        if (graphCanvas != nullptr)
            graphCanvas->repaint();
    }

    // =========================================================================
    // PluginChrome & Help overlay forwarding
    // =========================================================================
    void MrAmpView::setHelpOverlayOpen (bool open)
    {
        if (helpOverlay == nullptr)
            return;
        if (open)
        {
            dismissInlineEditor();
            if (chrome != nullptr && chrome->isControlsDrawerOpen())
                chrome->setControlsDrawerOpen (false);
        }
        helpOverlay->setVisible (open);
        if (open)
        {
            helpOverlay->toFront (true);
            helpOverlay->grabKeyboardFocus();
        }
        if (helpBtn != nullptr)
            helpBtn->repaint();
        repaint();
    }

    bool MrAmpView::isHelpOverlayOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    void MrAmpView::selectBank (int bankIndex) { if (chrome != nullptr) chrome->selectBank (bankIndex); }
    void MrAmpView::copyActiveBankToOther() { if (chrome != nullptr) chrome->copyActiveBankToOther(); }
    void MrAmpView::restoreActiveBankToPreset() { if (chrome != nullptr) chrome->restoreActiveBankToPreset(); }
    int MrAmpView::activeBankIndex() const noexcept { return chrome != nullptr ? chrome->activeBankIndex() : 0; }

    void MrAmpView::setControlsDrawerOpen (bool open)
    {
        if (open)
        {
            dismissInlineEditor();
            if (isHelpOverlayOpen())
                setHelpOverlayOpen (false);
        }
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrAmpView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrAmpView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0;
    }

    juce::String MrAmpView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Default");
    }

    // =========================================================================
    // Stereo insert audio tap ingestion & off-audio-thread FFT analyzer
    // =========================================================================
    void MrAmpView::pushInsertAudioBlock (const float* inL,
                                          const float* inR,
                                          const float* outL,
                                          const float* outR,
                                          int numSamples,
                                          double sampleRate) noexcept
    {
        if (numSamples <= 0)
            return;
        const double sr = std::max (8000.0, sampleRate);
        const double prevSr = tapSampleRate.load (std::memory_order_relaxed);
        if (std::abs (sr - prevSr) > 1.0)
        {
            tapRings[0].reset();
            tapRings[1].reset();
            tapSampleRate.store (sr, std::memory_order_release);
            discontinuityEpoch.fetch_add (1u, std::memory_order_acq_rel);
        }
        if (inL != nullptr && inR != nullptr)
            tapRings[0].push (inL, inR, numSamples);
        if (outL != nullptr && outR != nullptr)
            tapRings[1].push (outL, outR, numSamples);
        liveTapConnected.store (true, std::memory_order_release);
        audioDataSeq.fetch_add (1u, std::memory_order_release);
    }

    void MrAmpView::notifyInsertDiscontinuity() noexcept
    {
        tapRings[0].reset();
        tapRings[1].reset();
        discontinuityEpoch.fetch_add (1u, std::memory_order_acq_rel);
        audioDataSeq.fetch_add (1u, std::memory_order_release);
    }

    void MrAmpView::clearInsertAudioTap() noexcept
    {
        liveTapConnected.store (false, std::memory_order_release);
        tapRings[0].reset();
        tapRings[1].reset();
        discontinuityEpoch.fetch_add (1u, std::memory_order_acq_rel);
        audioDataSeq.fetch_add (1u, std::memory_order_release);
    }

    void MrAmpView::pollInsertTap()
    {
        const auto* fx = studio.player().builtInEffect (effectId);
        if (insertFeed.poll (fx, juce::Time::getMillisecondCounterHiRes()))
        {
            constexpr int most = dsp::InsertTap::maxRead;
            std::array<std::vector<float>, 4> lanes;
            for (auto& lane : lanes)
                lane.resize (static_cast<size_t> (most));
            const int got = fx->insertTap().read (insertReadFrom, most, lanes[0].data(), lanes[1].data(), lanes[2].data(), lanes[3].data());
            const double rate = studio.player().sampleRateInUse();
            pushInsertAudioBlock (lanes[0].data(), lanes[1].data(), lanes[2].data(), lanes[3].data(), got, rate > 0.0 ? rate : 48000.0);
            feedingFromEngine = true;
        }
        else if (feedingFromEngine && ! insertFeed.isLive())
        {
            feedingFromEngine = false;
            clearInsertAudioTap();
        }
    }

    bool MrAmpView::hasLiveInsertTap() const noexcept
    {
        return liveTapConnected.load (std::memory_order_acquire);
    }

    void MrAmpView::setAnalyzerTap (AnalyzerTap tap)
    {
        const bool tapChanged = (tap != currentTap);
        currentTap = tap;
        requestedTap.store (static_cast<int> (tap), std::memory_order_release);
        // Spec: switching taps releases Hold
        if (tapChanged && holdActive)
        {
            holdActive = false;
            if (holdBtn != nullptr)
            {
                holdBtn->setButtonText ("Hold");
                holdBtn->setSelectedState (false);
            }
        }
        if (tapChanged)
        {
            displayedSpecDb.fill (kSpecFloorDb);
            audioDataSeq.fetch_add (1u, std::memory_order_release);
        }
        if (tapInBtn != nullptr)
            tapInBtn->setSelectedState (currentTap == AnalyzerTap::input);
        if (tapOutBtn != nullptr)
            tapOutBtn->setSelectedState (currentTap == AnalyzerTap::output);
        repaint();
    }

    void MrAmpView::setAnalyzerHold (bool hold)
    {
        if (holdActive == hold)
            return;
        holdActive = hold;
        if (holdActive)
            heldSpecDb = displayedSpecDb;
        if (holdBtn != nullptr)
        {
            holdBtn->setButtonText (holdActive ? "Release" : "Hold");
            holdBtn->setSelectedState (holdActive);
        }
        repaint();
    }

    void MrAmpView::setReducedMotionOverride (std::optional<bool> state)
    {
        reducedMotionOverride = state;
        updateAnalyzerTimerRate();
        repaint();
    }

    bool MrAmpView::isReducedMotionActive() const noexcept
    {
        if (reducedMotionOverride.has_value())
            return *reducedMotionOverride;
        return setup::reducedMotionEnabled();
    }

    void MrAmpView::updateAnalyzerTimerRate()
    {
        if (! isVisible())
        {
            stopTimer();
            return;
        }
        const int hz = isReducedMotionActive() ? 2 : 30;
        startTimerHz (hz);
    }

    void MrAmpView::visibilityChanged()
    {
        workerViewVisible.store (isVisible(), std::memory_order_release);
        updateAnalyzerTimerRate();
    }

    bool MrAmpView::computeAnalyzerSnapshot (int tapIdx)
    {
        const std::lock_guard<std::mutex> lock (analyzerComputeMutex);
        const int safeTap = (tapIdx == 0) ? 0 : 1;
        const double sr = std::max (8000.0, tapSampleRate.load (std::memory_order_acquire));
        const int fftN = fftSizeForSampleRate (sr);
        const uint32_t epoch = discontinuityEpoch.load (std::memory_order_acquire);

        // Rebuild precomputed Hann window & radix-2 tables only when FFT size changes (off audio thread)
        if (workerFftSize != fftN)
        {
            workerFftSize = fftN;
            const size_t n = static_cast<size_t> (fftN);
            workerHann.resize (n);
            workerCos.resize (n);
            workerSin.resize (n);
            workerBitRev.resize (n);
            workerRe.resize (n);
            workerIm.resize (n);
            workerPower.resize (n / 2u);
            workerTempL.resize (n);
            workerTempR.resize (n);

            int logN = 0;
            for (int t = fftN; t > 1; t >>= 1)
                ++logN;
            for (size_t i = 0; i < n; ++i)
            {
                const double ang = kTwoPi * static_cast<double> (i) / static_cast<double> (fftN);
                workerHann[i] = static_cast<float> (0.5 - 0.5 * std::cos (ang));
                workerCos[i] = static_cast<float> (std::cos (ang));
                workerSin[i] = static_cast<float> (-std::sin (ang));
                uint32_t rev = 0u;
                uint32_t v = static_cast<uint32_t> (i);
                for (int b = 0; b < logN; ++b)
                {
                    rev = (rev << 1u) | (v & 1u);
                    v >>= 1u;
                }
                workerBitRev[i] = rev;
            }
        }

        const uint32_t nextBuf = 1u - (publishedSpecIndex.load (std::memory_order_relaxed) & 1u);
        auto& outBands = publishedSpecDb[nextBuf];

        if (! liveTapConnected.load (std::memory_order_acquire))
        {
            outBands.fill (kSpecFloorDb);
            publishedEpoch.store (epoch, std::memory_order_relaxed);
            publishedSpecIndex.store (nextBuf, std::memory_order_release);
            publishedSpecSeq.fetch_add (1u, std::memory_order_release);
            return true;
        }

        const auto& ring = tapRings[static_cast<size_t> (safeTap)];
        const uint32_t avail = ring.availableSamples.load (std::memory_order_acquire);
        if (avail == 0u)
        {
            outBands.fill (kSpecFloorDb);
            publishedEpoch.store (epoch, std::memory_order_relaxed);
            publishedSpecIndex.store (nextBuf, std::memory_order_release);
            publishedSpecSeq.fetch_add (1u, std::memory_order_release);
            return true;
        }

        const uint32_t copyN = std::min<uint32_t> (static_cast<uint32_t> (fftN), avail);
        const uint32_t wp = ring.writePos.load (std::memory_order_acquire);
        const uint32_t startPos = wp - copyN;
        const size_t padLead = static_cast<size_t> (fftN) - static_cast<size_t> (copyN);
        for (size_t i = 0; i < padLead; ++i)
        {
            workerTempL[i] = 0.0f;
            workerTempR[i] = 0.0f;
        }
        for (uint32_t i = 0; i < copyN; ++i)
        {
            const uint32_t idx = (startPos + i) & ringMask;
            workerTempL[padLead + i] = ring.left[idx];
            workerTempR[padLead + i] = ring.right[idx];
        }

        // Run radix-2 FFT independently per stereo channel (NEVER sum L+R waveforms)
        std::fill (workerPower.begin(), workerPower.end(), 0.0f);
        const float powerScale = 8.0f / (static_cast<float> (fftN) * static_cast<float> (fftN));
        const std::array<const std::vector<float>*, 2> chans {{ &workerTempL, &workerTempR }};

        for (const auto* ch : chans)
        {
            for (int i = 0; i < fftN; ++i)
            {
                workerRe[workerBitRev[static_cast<size_t> (i)]] = workerHann[static_cast<size_t> (i)] * (*ch)[static_cast<size_t> (i)];
                workerIm[static_cast<size_t> (i)] = 0.0f;
            }
            for (int h = 1; h < fftN; h <<= 1)
            {
                const int stride = fftN / (2 * h);
                for (int n = 0; n < fftN; n += 2 * h)
                {
                    int k = 0;
                    for (int i = n; i < n + h; ++i, k += stride)
                    {
                        const size_t iu = static_cast<size_t> (i);
                        const size_t iv = static_cast<size_t> (i + h);
                        const float c = workerCos[static_cast<size_t> (k)];
                        const float sn = workerSin[static_cast<size_t> (k)];
                        const float tr = workerRe[iv] * c - workerIm[iv] * sn;
                        const float ti = workerIm[iv] * c + workerRe[iv] * sn;
                        workerRe[iv] = workerRe[iu] - tr;
                        workerIm[iv] = workerIm[iu] - ti;
                        workerRe[iu] += tr;
                        workerIm[iu] += ti;
                    }
                }
            }
            const size_t halfN = static_cast<size_t> (fftN / 2);
            for (size_t k = 0; k < halfN; ++k)
                workerPower[k] += (workerRe[k] * workerRe[k] + workerIm[k] * workerIm[k]) * powerScale;
        }

        // Peak-preserving logarithmic buckets (20 Hz..20 kHz, bounded by Nyquist)
        const double nyquist = sr * 0.5;
        const int maxBin = fftN / 2 - 1;
        std::array<float, spectrumBandCount> rawBands {};
        for (int i = 0; i < spectrumBandCount; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (spectrumBandCount - 1);
            const double hz = 20.0 * std::pow (1000.0, t);
            if (hz >= nyquist)
            {
                rawBands[static_cast<size_t> (i)] = kSpecFloorDb;
                continue;
            }
            const double binF = hz * static_cast<double> (fftN) / sr;
            const int lo = std::clamp (static_cast<int> (std::lround (binF * 0.9875)), 1, maxBin);
            const int hi = std::clamp (static_cast<int> (std::lround (binF * 1.0125)), lo, maxBin);
            float peakPwr = 0.0f;
            for (int b = lo; b <= hi; ++b)
                peakPwr = std::max (peakPwr, workerPower[static_cast<size_t> (b)]);
            const float dbVal = 10.0f * std::log10 (peakPwr + 1.0e-12f);
            rawBands[static_cast<size_t> (i)] = std::clamp (dbVal, kSpecFloorDb, 0.0f);
        }

        // Soften neighboring valleys without lowering the strongest bin
        for (int i = 0; i < spectrumBandCount; ++i)
        {
            const float cur = rawBands[static_cast<size_t> (i)];
            const float prev = rawBands[static_cast<size_t> (std::max (0, i - 1))];
            const float next = rawBands[static_cast<size_t> (std::min (spectrumBandCount - 1, i + 1))];
            outBands[static_cast<size_t> (i)] = std::max (cur, (2.0f * cur + prev + next) * 0.25f);
        }

        publishedEpoch.store (epoch, std::memory_order_relaxed);
        publishedSpecIndex.store (nextBuf, std::memory_order_release);
        publishedSpecSeq.fetch_add (1u, std::memory_order_release);
        return true;
    }

    void MrAmpView::runAnalyzerWorkerLoop()
    {
        while (! workerStop.load (std::memory_order_acquire))
        {
            const uint32_t seq = audioDataSeq.load (std::memory_order_acquire);
            const uint32_t epoch = discontinuityEpoch.load (std::memory_order_acquire);
            const int tap = requestedTap.load (std::memory_order_acquire);
            const bool visible = workerViewVisible.load (std::memory_order_acquire);

            if (visible && (seq != workerLastDataSeq || epoch != workerLastEpoch || tap != workerLastTap))
            {
                workerLastDataSeq = seq;
                workerLastEpoch = epoch;
                workerLastTap = tap;
                (void) computeAnalyzerSnapshot (tap);
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (visible ? 16 : 50));
        }
    }

    void MrAmpView::processPendingAnalyzerFramesForTest()
    {
        const int tap = requestedTap.load (std::memory_order_acquire);
        (void) computeAnalyzerSnapshot (tap);
        stepAnalyzerBallistics (1.0 / 30.0);
    }

    void MrAmpView::triggerAnalyzerTickForTest (double elapsedSeconds)
    {
        stepAnalyzerBallistics (elapsedSeconds);
    }

    void MrAmpView::stepAnalyzerBallistics (double dtSeconds)
    {
        const double clampedDt = std::clamp (dtSeconds, 0.001, 2.0);
        const float releaseDb = static_cast<float> (60.0 * clampedDt); // ~60 dB/s release

        const uint32_t epoch = publishedEpoch.load (std::memory_order_acquire);
        if (epoch != uiLastEpoch)
        {
            uiLastEpoch = epoch;
            if (! holdActive)
                displayedSpecDb.fill (kSpecFloorDb);
        }

        const uint32_t bufIdx = publishedSpecIndex.load (std::memory_order_acquire) & 1u;
        const auto& target = publishedSpecDb[bufIdx];
        const bool tapLive = liveTapConnected.load (std::memory_order_acquire);

        bool changed = false;
        if (! holdActive)
        {
            for (int i = 0; i < spectrumBandCount; ++i)
            {
                const float tgt = tapLive ? target[static_cast<size_t> (i)] : kSpecFloorDb;
                const float prev = displayedSpecDb[static_cast<size_t> (i)];
                const float next = (tgt >= prev) ? tgt : std::max (tgt, prev - releaseDb);
                if (std::abs (next - prev) > 0.02f)
                {
                    displayedSpecDb[static_cast<size_t> (i)] = next;
                    changed = true;
                }
            }
        }

        if (changed && graphCanvas != nullptr)
            graphCanvas->repaint();
    }

    void MrAmpView::timerCallback()
    {
        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        pollInsertTap();

        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        const double dt = (lastBallisticsMs > 0.0) ? ((nowMs - lastBallisticsMs) * 0.001) : (1.0 / 30.0);
        lastBallisticsMs = nowMs;
        stepAnalyzerBallistics (dt);
    }

    float MrAmpView::displayedSpectrumDbAtHz (double freqHz) const noexcept
    {
        const double clamped = std::clamp (freqHz, 20.0, 20000.0);
        const double norm = std::log10 (clamped / 20.0) / 3.0;
        const int idx = std::clamp (static_cast<int> (std::lround (norm * static_cast<double> (spectrumBandCount - 1))),
                                    0, spectrumBandCount - 1);
        const auto& src = holdActive ? heldSpecDb : displayedSpecDb;
        return src[static_cast<size_t> (idx)];
    }

    // =========================================================================
    // Combined linear tone + cabinet / User IR response evaluation & caching
    // =========================================================================
    void MrAmpView::refreshUserIrDisplayCache (const model::Effect& e)
    {
        const double sr = hostSampleRate();
        const bool alignOn = cachedParams[dsp::mrAmp::irAlignIndex] >= 0.5f;

        const juce::File fA (juce::String::fromUTF8 (e.irPathA.c_str()));
        const juce::File fB (juce::String::fromUTF8 (e.irPathB.c_str()));
        const int64_t modA = fA.existsAsFile() ? fA.getLastModificationTime().toMilliseconds() : 0;
        const int64_t modB = fB.existsAsFile() ? fB.getLastModificationTime().toMilliseconds() : 0;

        if (e.irPathA == cachedIrPathA && e.irPathB == cachedIrPathB
            && modA == cachedIrModA && modB == cachedIrModB
            && std::abs (sr - cachedIrSampleRate) < 1.0
            && alignOn == cachedIrAlign)
        {
            return;
        }

        cachedIrPathA = e.irPathA;
        cachedIrPathB = e.irPathB;
        cachedIrModA = modA;
        cachedIrModB = modB;
        cachedIrSampleRate = sr;
        cachedIrAlign = alignOn;
        irDisplayHasA = false;
        irDisplayHasB = false;
        irShiftSamples = 0;

        dsp::mrAmp::RawIr rawA, rawB;
        const bool okA = loadWavIrChannels (e.irPathA, rawA);
        const bool okB = loadWavIrChannels (e.irPathB, rawB);

        std::vector<float> aL, aR, bL, bR;
        if (okA)
        {
            aL = resampleIrForDisplay (rawA.left, rawA.sampleRate, sr);
            aR = rawA.right.empty() ? aL : resampleIrForDisplay (rawA.right, rawA.sampleRate, sr);
        }
        if (okB)
        {
            bL = resampleIrForDisplay (rawB.left, rawB.sampleRate, sr);
            bR = rawB.right.empty() ? bL : resampleIrForDisplay (rawB.right, rawB.sampleRate, sr);
        }

        if (alignOn && ! aL.empty() && ! bL.empty())
        {
            const int lag = dsp::findPositiveCorrelationLag (aL, aR, bL, bR, 512);
            irShiftSamples = lag;
            if (lag != 0)
            {
                bL = shiftIrChannel (bL, lag);
                bR = shiftIrChannel (bR, lag);
            }
        }

        if (! aL.empty())
        {
            computeIrComplexCurve (aL, sr, irRespA[0]);
            computeIrComplexCurve (aR, sr, irRespA[1]);
            irDisplayHasA = true;
        }
        if (! bL.empty())
        {
            computeIrComplexCurve (bL, sr, irRespB[0]);
            computeIrComplexCurve (bR, sr, irRespB[1]);
            irDisplayHasB = true;
        }
        responseCacheDirty = true;
    }

    double MrAmpView::currentResponseDbAtHz (double freqHz) const noexcept
    {
        const double sr = hostSampleRate();
        double db = computeToneStackMagnitudeDb (freqHz,
                                                 cachedParams[dsp::mrAmp::bassIndex],
                                                 cachedParams[dsp::mrAmp::midIndex],
                                                 cachedParams[dsp::mrAmp::trebleIndex],
                                                 cachedParams[dsp::mrAmp::presenceIndex],
                                                 sr);
        const bool cabOff = cachedParams[dsp::mrAmp::cabBypassIndex] >= 0.5f;
        if (cabOff)
            return db;

        const bool userIrMode = cachedParams[dsp::mrAmp::cabModeIndex] >= 0.5f;
        if (! userIrMode)
        {
            const int cm = std::clamp (juce::roundToInt (cachedParams[dsp::mrAmp::cabModelIndex]), 0, 3);
            db += computeBuiltInCabMagnitudeDb (freqHz, cm, sr);
            return db;
        }

        // User IR mode: NEVER cascade built-in cab! Combine aligned weighted complex IR stereo power.
        if (! irDisplayHasA && ! irDisplayHasB)
            return db;

        const double clamped = std::clamp (freqHz, 20.0, 20000.0);
        const double norm = std::log10 (clamped / 20.0) / 3.0;
        const size_t n = static_cast<size_t> (std::clamp (static_cast<int> (std::lround (norm * static_cast<double> (responsePoints - 1))),
                                                          0, responsePoints - 1));
        const double blend = std::clamp (static_cast<double> (cachedParams[dsp::mrAmp::irBlendIndex]), 0.0, 1.0);
        const double wA = (irDisplayHasA && irDisplayHasB) ? (1.0 - blend) : (irDisplayHasA ? 1.0 : 0.0);
        const double wB = (irDisplayHasA && irDisplayHasB) ? blend : (irDisplayHasB ? 1.0 : 0.0);

        double pwrSum = 0.0;
        for (size_t c = 0; c < 2u; ++c)
        {
            std::complex<double> h (0.0, 0.0);
            if (irDisplayHasA) h += irRespA[c][n] * wA;
            if (irDisplayHasB) h += irRespB[c][n] * wB;
            pwrSum += std::norm (h);
        }
        const double irDb = 10.0 * std::log10 (std::max (1.0e-12, 0.5 * pwrSum))
                          + static_cast<double> (cachedParams[dsp::mrAmp::irTrimIndex]);
        return db + irDb;
    }

    void MrAmpView::rebuildStaticGridCache (const BodyGeometry&)
    {
        if (graphCanvas == nullptr)
            return;
        cachedGridW = graphCanvas->getWidth();
        cachedGridH = graphCanvas->getHeight();
        cachedMinorGrid.clear();
        cachedMajorGrid.clear();
        cachedZeroLine.clear();

        const auto inter = graphCanvas->interiorRect();
        // Horizontal lines (i = 0..6; i = 3 is 0 dB)
        for (int i = 0; i <= 6; ++i)
        {
            const float y = inter.getY() + static_cast<float> (i) * (inter.getHeight() / 6.0f);
            auto& target = (i == 3) ? cachedZeroLine : cachedMajorGrid;
            target.startNewSubPath (inter.getX(), y);
            target.lineTo (inter.getRight(), y);
        }

        // Logarithmic vertical frequency grid lines
        for (double decade = 10.0; decade <= 10000.0; decade *= 10.0)
        {
            for (int m = 1; m < 10; ++m)
            {
                const double hz = decade * static_cast<double> (m);
                if (hz < 20.0 || hz > 20000.0)
                    continue;
                const double norm = std::log10 (hz / 20.0) / 3.0;
                const float x = inter.getX() + static_cast<float> (norm) * inter.getWidth();
                auto& target = (m == 1 || m == 2 || m == 5) ? cachedMajorGrid : cachedMinorGrid;
                target.startNewSubPath (x, inter.getY());
                target.lineTo (x, inter.getBottom());
            }
        }
        // Rightmost 20k edge line
        cachedMajorGrid.startNewSubPath (inter.getRight(), inter.getY());
        cachedMajorGrid.lineTo (inter.getRight(), inter.getBottom());
        responseCacheDirty = true;
    }

    void MrAmpView::rebuildResponseCache (const BodyGeometry&)
    {
        if (graphCanvas == nullptr)
            return;
        cachedResponseStroke.clear();
        cachedResponseFill.clear();

        const auto inter = graphCanvas->interiorRect();
        for (int i = 0; i < responsePoints; ++i)
        {
            const double t = static_cast<double> (i) / static_cast<double> (responsePoints - 1);
            const double hz = 20.0 * std::pow (1000.0, t);
            const double db = currentResponseDbAtHz (hz);
            cachedResponseDb[static_cast<size_t> (i)] = static_cast<float> (db);
            const double normY = (18.0 - std::clamp (db, -18.0, 18.0)) / 36.0;
            const float px = inter.getX() + static_cast<float> (t) * inter.getWidth();
            const float py = inter.getY() + static_cast<float> (normY) * inter.getHeight();
            if (i == 0)
            {
                cachedResponseStroke.startNewSubPath (px, py);
                cachedResponseFill.startNewSubPath (px, inter.getBottom());
                cachedResponseFill.lineTo (px, py);
            }
            else
            {
                cachedResponseStroke.lineTo (px, py);
                cachedResponseFill.lineTo (px, py);
            }
        }
        cachedResponseFill.lineTo (inter.getRight(), inter.getBottom());
        cachedResponseFill.closeSubPath();

        for (int i = 0; i < 3; ++i)
            cachedNodePoints[static_cast<size_t> (i)] = graphCanvas->nodeLocalPos (i);
        responseCacheDirty = false;
    }

    void MrAmpView::paintCabinetCurve (juce::Graphics& g, juce::Rectangle<float> inter, float s) const
    {
        juce::Graphics::ScopedSaveState clipState (g);
        g.reduceClipRegion (inter.toNearestInt());

        const auto& lk = currentLook();
        const juce::Colour pink = pinkColour();
        const juce::Colour roseDeep = colour::record.interpolatedWith (pink, 0.45f);

        // 1. Pink translucent wash under linear tone + cabinet response curve
        {
            juce::ColourGradient roseGrad (pink.withAlpha (lk.dark ? 0.32f : 0.24f),
                                           inter.getX(), inter.getY(),
                                           roseDeep.withAlpha (lk.dark ? 0.10f : 0.08f),
                                           inter.getX(), inter.getBottom(), false);
            g.setGradientFill (roseGrad);
            g.fillPath (cachedResponseFill);
        }

        // 2. Live stereo orange spectrum (peaks from actual insert audio or Held snapshot)
        const auto& spec = holdActive ? heldSpecDb : displayedSpecDb;
        bool hasEnergy = false;
        for (float v : spec)
        {
            if (v > kSpecFloorDb + 0.25f)
            {
                hasEnergy = true;
                break;
            }
        }
        if (hasEnergy)
        {
            juce::Path specLine, specFill;
            for (int i = 0; i < spectrumBandCount; ++i)
            {
                const float t = static_cast<float> (i) / static_cast<float> (spectrumBandCount - 1);
                const float px = inter.getX() + t * inter.getWidth();
                const float normDb = std::clamp ((spec[static_cast<size_t> (i)] + 90.0f) / 90.0f, 0.0f, 1.0f);
                const float py = inter.getBottom() - normDb * inter.getHeight();
                if (i == 0)
                {
                    specLine.startNewSubPath (px, py);
                    specFill.startNewSubPath (px, inter.getBottom());
                    specFill.lineTo (px, py);
                }
                else
                {
                    specLine.lineTo (px, py);
                    specFill.lineTo (px, py);
                }
            }
            specFill.lineTo (inter.getRight(), inter.getBottom());
            specFill.closeSubPath();

            juce::ColourGradient fireGrad (spectrumPeakColour().withAlpha (lk.dark ? 0.96f : 0.88f),
                                           inter.getX(), inter.getY(),
                                           spectrumBaseColour().withAlpha (lk.dark ? 0.22f : 0.16f),
                                           inter.getX(), inter.getBottom(), false);
            fireGrad.addColour (0.35, spectrumHotColour().withAlpha (lk.dark ? 0.88f : 0.78f));
            fireGrad.addColour (0.68, spectrumBaseColour().withAlpha (lk.dark ? 0.58f : 0.45f));
            g.setGradientFill (fireGrad);
            g.fillPath (specFill);

            g.setColour (spectrumHotColour());
            g.strokePath (specLine, juce::PathStrokeType (std::max (1.1f, 1.45f * s),
                                                          juce::PathStrokeType::curved,
                                                          juce::PathStrokeType::rounded));
        }

        // 3. Pink linear response curve (halo + crisp pink line; dashed reference when bypassed)
        g.setColour (colour::canvas.withAlpha (0.68f));
        g.strokePath (cachedResponseStroke, juce::PathStrokeType (std::max (2.6f, 4.0f * s),
                                                                  juce::PathStrokeType::curved,
                                                                  juce::PathStrokeType::rounded));
        const juce::Colour curveCol = bypassed ? pink.withAlpha (0.72f) : pink;
        g.setColour (curveCol);
        if (bypassed)
        {
            juce::Path dashed;
            const float lengths[2] = { 6.0f * s, 4.0f * s };
            juce::PathStrokeType (std::max (1.6f, 2.3f * s)).createDashedStroke (dashed, cachedResponseStroke, lengths, 2);
            g.fillPath (dashed);
        }
        else
        {
            g.strokePath (cachedResponseStroke, juce::PathStrokeType (std::max (1.6f, 2.3f * s),
                                                                      juce::PathStrokeType::curved,
                                                                      juce::PathStrokeType::rounded));
        }
    }

    // =========================================================================
    // Refresh from model
    // =========================================================================
    void MrAmpView::projectChanged() { refresh(); }

    void MrAmpView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        if (chrome != nullptr)
            chrome->refreshFromModel();

        bypassed = e->bypassed;
        for (int i = 0; i < numParams; ++i)
            cachedParams[static_cast<size_t> (i)] = readParam (i);

        const int curMode = std::clamp (juce::roundToInt (cachedParams[dsp::mrAmp::modeIndex]), 0, 2);
        const int curCabModel = std::clamp (juce::roundToInt (cachedParams[dsp::mrAmp::cabModelIndex]), 0, 3);
        const bool cabOn = cachedParams[dsp::mrAmp::cabBypassIndex] < 0.5f;
        const bool osOn = cachedParams[dsp::mrAmp::oversampleIndex] >= 0.5f;
        const bool userIrMode = cachedParams[dsp::mrAmp::cabModeIndex] >= 0.5f;
        const bool irAlignOn = cachedParams[dsp::mrAmp::irAlignIndex] >= 0.5f;

        for (int i = 0; i < 3; ++i)
            voicingBtns[static_cast<size_t> (i)]->setSelectedState (curMode == i);
        osSwitch->setToggleState (osOn, juce::dontSendNotification);
        cabSwitch->setToggleState (cabOn, juce::dontSendNotification);

        cabModeBtns[0]->setSelectedState (! userIrMode);
        cabModeBtns[1]->setSelectedState (userIrMode);

        for (int i = 0; i < 4; ++i)
        {
            cabCards[static_cast<size_t> (i)]->setVisible (! userIrMode);
            cabCards[static_cast<size_t> (i)]->setSelectedState (curCabModel == i);
            cabCards[static_cast<size_t> (i)]->setAlpha (bypassed ? 0.50f : (cabOn ? 1.0f : 0.52f));
        }

        // User IR slot descriptions & display curve cache
        auto describeSlot = [] (const std::string& path, bool& hasPathOut, bool& missingOut, juce::String& nameOut)
        {
            hasPathOut = ! path.empty();
            missingOut = false;
            if (path.empty())
            {
                nameOut = "Load WAV";
                return;
            }
            const juce::File f (juce::String::fromUTF8 (path.c_str()));
            if (! f.existsAsFile())
            {
                missingOut = true;
                nameOut = "MISSING (" + f.getFileName() + ")";
                return;
            }
            nameOut = f.getFileNameWithoutExtension();
        };
        describeSlot (e->irPathA, irHasPathA, irMissingA, irNameA);
        describeSlot (e->irPathB, irHasPathB, irMissingB, irNameB);

        refreshUserIrDisplayCache (*e);
        if (const auto* running = studio.player().builtInEffect (effectId))
        {
            const auto info = dsp::mrAmp::installedBankInfo (*running);
            if (info.hasA && info.hasB)
                irShiftSamples = info.alignmentShiftSamples;
        }

        irSlotABtn->setVisible (userIrMode);
        irSlotBBtn->setVisible (userIrMode);
        irBlendSlider->setVisible (userIrMode);
        irTrimSlider->setVisible (userIrMode);
        irAlignSwitch->setVisible (userIrMode);

        irSlotABtn->setSlotState (irNameA, irHasPathA, irMissingA);
        irSlotBBtn->setSlotState (irNameB, irHasPathB, irMissingB);
        irBlendSlider->setValue (cachedParams[dsp::mrAmp::irBlendIndex]);
        irTrimSlider->setValue (cachedParams[dsp::mrAmp::irTrimIndex]);
        irAlignSwitch->setToggleState (irAlignOn, juce::dontSendNotification);

        const float irAlpha = bypassed ? 0.50f : (cabOn ? 1.0f : 0.58f);
        irSlotABtn->setAlpha (irAlpha);
        irSlotBBtn->setAlpha (irAlpha);
        irBlendSlider->setAlpha (irAlpha);
        irTrimSlider->setAlpha (irAlpha);
        irAlignSwitch->setAlpha (irAlpha);

        // Update 7 lower knobs & readouts
        const float ctrlAlpha = bypassed ? 0.55f : 1.0f;
        for (int slot = 0; slot < numKnobs; ++slot)
        {
            const int pIdx = kKnobParamIndices[static_cast<size_t> (slot)];
            const float val = cachedParams[static_cast<size_t> (pIdx)];
            auto& knob = knobs[static_cast<size_t> (slot)];
            if (! knob.isMouseButtonDown())
                knob.setValue (val, juce::dontSendNotification);
            knob.setAlpha (ctrlAlpha);
            readouts[static_cast<size_t> (slot)]->setButtonText (formatParamValue (pIdx, val));
            readouts[static_cast<size_t> (slot)]->setAlpha (ctrlAlpha);
        }

        responseCacheDirty = true;
        if (graphCanvas != nullptr)
            graphCanvas->repaint();
        repaint();
    }

    // =========================================================================
    // Geometry & Layout
    // =========================================================================
    MrAmpView::BodyGeometry MrAmpView::computeBodyGeometry() const noexcept
    {
        BodyGeometry bg;
        const auto bounds = getLocalBounds();
        bg.sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
        const float rawSy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
        const float sc = currentScale();
        const float topY = static_cast<float> (bounds.getY())
                         + static_cast<float> (std::max (40, juce::roundToInt (static_cast<float> (PluginChrome::headerHeight) * sc)))
                         + std::max (1.0f, sc);
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * rawSy));
        const float footTopY = static_cast<float> (bounds.getBottom() - footH - std::max (2, juce::roundToInt (6.0f * rawSy)));
        const float availH = std::max (40.0f, footTopY - topY - std::max (1.0f, 2.0f * rawSy));
        bg.ox = static_cast<float> (bounds.getX());
        bg.oy = topY;
        bg.sy = availH / 378.0f;
        bg.s = std::min (bg.sx, bg.sy);
        return bg;
    }

    void MrAmpView::resized()
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;
        chrome->layout (getLocalBounds(), s);

        const auto bg = computeBodyGeometry();

        // Left upper card: In / Out / Hold + Plot box
        tapInBtn->setBounds    (bg.rect (374.0f,  87.0f,  58.0f,  27.0f));
        tapOutBtn->setBounds   (bg.rect (435.0f,  87.0f,  58.0f,  27.0f));
        holdBtn->setBounds     (bg.rect (506.0f,  87.0f,  81.0f,  27.0f));
        graphCanvas->setBounds (bg.rect ( 21.0f, 122.0f, 575.0f, 206.0f));

        // Right upper card: Amplifier + Cabinet
        osSwitch->setBounds (bg.rect (842.0f, 86.0f, 98.0f, 22.0f));
        for (int i = 0; i < 3; ++i)
            voicingBtns[static_cast<size_t> (i)]->setBounds (bg.rect (627.0f + static_cast<float> (i) * 104.0f, 114.0f, 99.0f, 30.0f));

        cabSwitch->setBounds (bg.rect (842.0f, 160.0f, 98.0f, 22.0f));
        for (int i = 0; i < 2; ++i)
            cabModeBtns[static_cast<size_t> (i)]->setBounds (bg.rect (627.0f + static_cast<float> (i) * 155.0f, 188.0f, 151.0f, 28.0f));

        for (int i = 0; i < 4; ++i)
        {
            const float cx = 627.0f + static_cast<float> (i % 2) * 155.0f;
            const float cy = 226.0f + static_cast<float> (i / 2) * 49.0f;
            cabCards[static_cast<size_t> (i)]->setBounds (bg.rect (cx, cy, 151.0f, 43.0f));
        }

        // User IR A/B layout (matches Mr-Amp-v5.1.svg frame 6)
        irSlotABtn->setBounds    (bg.rect (627.0f, 225.0f, 151.0f, 27.0f));
        irSlotBBtn->setBounds    (bg.rect (782.0f, 225.0f, 151.0f, 27.0f));
        irBlendSlider->setBounds (bg.rect (627.0f, 277.0f, 143.0f, 18.0f));
        irTrimSlider->setBounds  (bg.rect (786.0f, 277.0f, 143.0f, 18.0f));
        irAlignSwitch->setBounds (bg.rect (628.0f, 302.0f, 94.0f,  22.0f));

        // Lower 7 knobs & readouts
        const float boxW = kKnobBoxSide * bg.sx;
        const float boxH = kKnobBoxSide * bg.sy;
        for (int i = 0; i < numKnobs; ++i)
        {
            const float cx = bg.px (kKnobCentersX[static_cast<size_t> (i)]);
            const float cy = bg.py (kKnobCenterY);
            knobs[static_cast<size_t> (i)].setBounds (juce::roundToInt (cx - boxW * 0.5f),
                                                      juce::roundToInt (cy - boxH * 0.5f),
                                                      std::max (24, juce::roundToInt (boxW)),
                                                      std::max (24, juce::roundToInt (boxH)));
            const float rw = 82.0f * bg.sx;
            const float rh = 19.0f * bg.sy;
            readouts[static_cast<size_t> (i)]->setBounds (juce::roundToInt (cx - rw * 0.5f),
                                                          juce::roundToInt (bg.py (437.0f)),
                                                          std::max (36, juce::roundToInt (rw)),
                                                          std::max (14, juce::roundToInt (rh)));
        }

        // Footer Help pill positioned cleanly in open footer gap without colliding with PluginChrome
        const float rawSy = static_cast<float> (getHeight()) / static_cast<float> (baseHeight);
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * rawSy));
        const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * rawSy));
        const int btnH = std::clamp (juce::roundToInt (28.0f * rawSy), 18, 32);
        const int btnY = footY + (footH - btnH) / 2;
        const int helpW = std::clamp (juce::roundToInt (74.0f * bg.sx), 48, 92);
        const float helpLogicalX = (s < 0.70f) ? 550.0f : 478.0f;
        helpBtn->setBounds (juce::roundToInt (helpLogicalX * bg.sx), btnY, helpW, btnH);

        if (helpOverlay != nullptr)
        {
            auto ovRect = chrome->contentArea (getLocalBounds(), s).reduced (std::max (8, juce::roundToInt (24.0f * bg.sx)),
                                                                             std::max (6, juce::roundToInt (10.0f * bg.sy)));
            helpOverlay->setBounds (ovRect);
        }

        rebuildStaticGridCache (bg);
        rebuildResponseCache (bg);
    }

    // =========================================================================
    // Painting
    // =========================================================================
    void MrAmpView::paint (juce::Graphics& g)
    {
        const float s = currentScale();
        if (chrome == nullptr)
            return;

        chrome->paint (g, getLocalBounds(), s, true);

        const auto bg = computeBodyGeometry();
        const auto& lk = currentLook();
        const juce::Colour hair = cardHairlineColour();

        auto paintPanelCard = [&] (juce::Rectangle<float> rect, float radLogical)
        {
            const float rad = std::clamp (radLogical * bg.s, 5.0f, 16.0f);
            juce::ColourGradient grad (colour::panel.interpolatedWith (colour::text, lk.dark ? 0.045f : 0.0f),
                                       rect.getX(), rect.getY(),
                                       colour::panel.interpolatedWith (colour::canvas, lk.dark ? 0.12f : 0.04f),
                                       rect.getX(), rect.getBottom(), false);
            grad.addColour (0.5, colour::panel);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (rect, rad);
            g.setColour (hair);
            g.drawRoundedRectangle (rect.reduced (0.5f), rad, 1.0f);
        };

        // 1. Left upper card: Response & live spectrum container + legend header
        paintPanelCard (bg.rectF (12.0f, 78.0f, 593.0f, 259.0f), 11.0f);

        // Pink curve legend icon & label
        {
            const float ly = bg.py (101.0f);
            const juce::Colour pink = pinkColour();
            g.setColour (pink);
            g.drawLine (bg.px (28.0f), ly, bg.px (45.0f), ly, std::max (1.6f, 2.2f * bg.s));
            const float dotR = std::max (2.2f, 3.3f * bg.s);
            g.fillEllipse (bg.px (36.5f) - dotR, ly - dotR, dotR * 2.0f, dotR * 2.0f);

            const bool cabOff = cachedParams[dsp::mrAmp::cabBypassIndex] >= 0.5f;
            const bool userIrMode = cachedParams[dsp::mrAmp::cabModeIndex] >= 0.5f;
            juce::String curveTitle = cabOff ? "TONE"
                                             : (userIrMode ? (hasLoadedUserIrForDisplay() ? "TONE + IR" : "TONE")
                                                           : "TONE + CAB");
            if (bypassed)
                curveTitle += " (REF)";
            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.6f * bg.s, 9.0f, 15.0f), Weight::semibold));
            g.drawText (curveTitle, bg.rect (52.0f, 91.0f, 118.0f, 20.0f), juce::Justification::centredLeft, true);
        }

        // Orange spectrum icon & honest live status label
        {
            const bool live = hasLiveInsertTap();
            const juce::Colour barCol = (live || holdActive) ? spectrumHotColour() : colour::textDim;
            constexpr std::array<float, 5> barH {{ 4.0f, 9.0f, 14.0f, 7.0f, 3.0f }};
            const float baseY = bg.py (107.0f);
            g.setColour (barCol);
            for (int j = 0; j < 5; ++j)
            {
                const float bx = bg.px (174.0f + static_cast<float> (j) * 3.5f);
                g.drawLine (bx, baseY, bx, baseY - barH[static_cast<size_t> (j)] * bg.sy, std::max (1.5f, 2.3f * bg.s));
            }
            const juce::String specStatus = holdActive ? "HELD"
                                          : ! live ? "NO LIVE TAP"
                                          : isReducedMotionActive() ? "SPECTRUM"
                                                                    : "LIVE";
            g.setColour (barCol);
            g.setFont (font (std::clamp (12.2f * bg.s, 8.8f, 14.5f), Weight::semibold));
            g.drawText (specStatus, bg.rect (196.0f, 91.0f, 168.0f, 20.0f), juce::Justification::centredLeft, true);
        }

        // 2. Right upper card: Amplifier & Cabinet
        paintPanelCard (bg.rectF (614.0f, 78.0f, 334.0f, 259.0f), 11.0f);

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (11.8f * bg.s, 8.5f, 14.0f), Weight::semibold));
        g.drawText ("AMPLIFIER", bg.rect (628.0f, 88.0f, 140.0f, 18.0f), juce::Justification::centredLeft, false);

        g.setColour (hair);
        g.drawLine (bg.px (627.0f), bg.py (155.0f), bg.px (934.0f), bg.py (155.0f), 1.0f);

        g.setColour (colour::textDim);
        g.drawText ("CABINET", bg.rect (628.0f, 162.0f, 140.0f, 18.0f), juce::Justification::centredLeft, false);

        // User IR labels & status readout when User IR mode is active
        const bool userIrMode = cachedParams[dsp::mrAmp::cabModeIndex] >= 0.5f;
        if (userIrMode)
        {
            const int blendPct = juce::roundToInt (cachedParams[dsp::mrAmp::irBlendIndex] * 100.0f);
            g.setFont (font (std::clamp (11.8f * bg.s, 8.5f, 14.0f), Weight::semibold));
            g.setColour (colour::text);
            g.drawText ("Blend", bg.rect (628.0f, 258.0f, 60.0f, 16.0f), juce::Justification::centredLeft, false);
            g.drawText ("Trim",  bg.rect (786.0f, 258.0f, 60.0f, 16.0f), juce::Justification::centredLeft, false);

            g.setFont (monoFont (std::clamp (11.5f * bg.s, 8.5f, 13.5f)));
            g.setColour (colour::textDim);
            g.drawText (juce::String (100 - blendPct) + " / " + juce::String (blendPct),
                        bg.rect (690.0f, 258.0f, 80.0f, 16.0f), juce::Justification::centredRight, false);
            g.drawText (formatDbSigned (cachedParams[dsp::mrAmp::irTrimIndex]),
                        bg.rect (846.0f, 258.0f, 86.0f, 16.0f), juce::Justification::centredRight, false);

            juce::String irMeta;
            juce::Colour irMetaCol = colour::textDim;
            if (irMissingA || irMissingB)
            {
                irMeta = "Missing WAV - click slot";
                irMetaCol = colour::warning;
            }
            else if (irDisplayHasA && irDisplayHasB)
            {
                const bool alignOn = cachedParams[dsp::mrAmp::irAlignIndex] >= 0.5f;
                irMeta = juce::String (alignOn ? irShiftSamples : 0) + " smp";
            }
            else if (irDisplayHasA || irDisplayHasB)
            {
                irMeta = "Single IR";
            }
            else
            {
                irMeta = "No IR - amp only";
            }
            g.setColour (irMetaCol);
            g.setFont (font (std::clamp (11.6f * bg.s, 8.5f, 13.5f), Weight::medium));
            g.drawText (irMeta, bg.rect (730.0f, 304.0f, 202.0f, 18.0f), juce::Justification::centredRight, true);
        }

        // 3. Lower 7-knob card + knob titles
        paintPanelCard (bg.rectF (12.0f, 346.0f, 936.0f, 110.0f), 10.0f);

        g.setColour (colour::text);
        g.setFont (font (std::clamp (12.8f * bg.s, 9.2f, 15.2f), Weight::semibold));
        for (int i = 0; i < numKnobs; ++i)
        {
            const float cx = bg.px (kKnobCentersX[static_cast<size_t> (i)]);
            g.drawText (kKnobLabels[static_cast<size_t> (i)],
                        juce::Rectangle<int> (juce::roundToInt (cx - 56.0f * bg.sx),
                                              juce::roundToInt (bg.py (348.0f)),
                                              std::max (40, juce::roundToInt (112.0f * bg.sx)),
                                              std::max (14, juce::roundToInt (18.0f * bg.sy))),
                        juce::Justification::centred, true);
        }

        // 4. Footer latency readout (right of Help button, left of PluginChrome "Color" label)
        if (s >= 0.70f)
        {
            const int footH = std::max (28, juce::roundToInt (static_cast<float> (PluginChrome::footerHeight) * bg.sy));
            const int footY = getHeight() - footH - std::max (2, juce::roundToInt (6.0f * bg.sy));
            const bool osOn = cachedParams[dsp::mrAmp::oversampleIndex] >= 0.5f;
            const juce::String latText = bypassed ? "Bypassed"
                                                  : (osOn ? "4x - 16 samples" : "1x - 0 samples");
            g.setColour (colour::textDim);
            g.setFont (monoFont (std::clamp (11.5f * bg.s, 8.8f, 13.5f)));
            g.drawText (latText,
                        juce::Rectangle<int> (juce::roundToInt (546.0f * bg.sx), footY,
                                              std::max (80, juce::roundToInt (226.0f * bg.sx)), footH),
                        juce::Justification::centredRight, true);
        }
    }

    void MrAmpView::lookAndFeelChanged()
    {
        if (helpOverlay != nullptr)
            helpOverlay->lookAndFeelChanged();
        repaint();
    }

    void MrAmpView::mouseDown (const juce::MouseEvent& e)
    {
        dismissInlineEditor();
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrAmpView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::F1Key)
        {
            setHelpOverlayOpen (! isHelpOverlayOpen());
            return true;
        }
        if (k == juce::KeyPress::escapeKey && isHelpOverlayOpen())
        {
            setHelpOverlayOpen (false);
            return true;
        }
        return false;
    }
}
