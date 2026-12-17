#include "MrMuCompView.h"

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
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr float kDegToRad = kPi / 180.0f;

        constexpr float kDesignW = 960.0f;
        constexpr float kDesignH = 480.0f;
        constexpr float kDialStartDeg = -137.0f;
        constexpr float kDialEndDeg   =  137.0f;
        constexpr float kDialSweepDeg =  274.0f;

        constexpr int kInputGainIdx    = dsp::mrMuComp::inputGainIndex;    // 0
        constexpr int kThresholdIdx    = dsp::mrMuComp::thresholdIndex;    // 1
        constexpr int kTimeConstantIdx = dsp::mrMuComp::timeConstantIndex; // 2
        constexpr int kScFilterIdx     = dsp::mrMuComp::scFilterIndex;     // 3
        constexpr int kDcBiasIdx       = dsp::mrMuComp::dcBiasIndex;       // 4
        constexpr int kOutputGainIdx   = dsp::mrMuComp::outputGainIndex;   // 5
        constexpr int kExtScIdx        = dsp::mrMuComp::extScIndex;        // 6
        constexpr int kMixIdx          = dsp::mrMuComp::mixIndex;          // 7

        // Visual left-to-right column order (canonical param IDs are always used for host/DSP/automation)
        constexpr std::array<int, 8> kVisualOrder {
            kInputGainIdx,
            kThresholdIdx,
            kDcBiasIdx,
            kTimeConstantIdx,
            kScFilterIdx,
            kExtScIdx,
            kOutputGainIdx,
            kMixIdx
        };

        constexpr std::array<const char*, 6> kTimeShortLabels {
            "0.3 s", "0.8 s", "2.0 s", "5.0 s", "Auto", "Master"
        };
        constexpr std::array<const char*, 6> kTimeFullDescriptions {
            "1 - 0.2 ms atk / 0.3 s rel",
            "2 - 0.2 ms atk / 0.8 s rel",
            "3 - 0.4 ms atk / 2.0 s rel",
            "4 - 0.8 ms atk / 5.0 s rel",
            "5 - 0.4 ms atk / Auto (0.2 + 2.0 s)",
            "6 - 0.2 ms atk / Master (0.3 + 2.0 + 10.0 s)"
        };
        constexpr std::array<float, 6> kTimeAttackMs { 0.2f, 0.2f, 0.4f, 0.8f, 0.4f, 0.2f };

        [[nodiscard]] juce::String utf8ArrowRight() { return juce::String::fromUTF8 ("\xE2\x86\x92"); }
        [[nodiscard]] juce::String utf8Middot()     { return juce::String::fromUTF8 ("\xC2\xB7"); }
        [[nodiscard]] juce::String utf8Minus()      { return juce::String::fromUTF8 ("\xE2\x88\x92"); }
        [[nodiscard]] juce::String utf8Ellipsis()   { return juce::String::fromUTF8 ("\xE2\x80\xA6"); }

        struct ParamUiSpec
        {
            const char* paramId;
            const char* label;
            const char* compactLabel;
            const char* tooltip;
            double minVal;
            double maxVal;
            double defaultVal;
            bool logarithmic;
            bool stepped;
            bool bipolar;
            bool isToggle;
        };

        // Indexed by canonical ParamSpec index 0..7
        constexpr std::array<ParamUiSpec, 8> kParamUiSpecs {{
            { "input_gain", "Input", "Input",
              "Input drive before the transformer (-24 to +24 dB; Shift for fine drag, double-click resets)",
              -24.0, 24.0, 0.0, false, false, true, false },
            { "threshold", "Threshold", "Threshold",
              "Vari-Mu threshold dial (0 = 0 dB to 10 = -40 dB; clockwise lowers threshold for more compression)",
              0.0, 10.0, 0.0, false, false, false, false },
            { "time_constant", "Time Constant", "Time",
              "6-position stepped attack/release selector (1-4 fixed, 5 dual-stage Auto, 6 three-stage Master)",
              0.0, 5.0, 0.0, false, true, false, false },
            { "sc_filter", "SC Filter", "SC Filter",
              "Detector-only 12 dB/oct Butterworth high-pass filter (Off <= 20.5 Hz up to 1000 Hz logarithmic)",
              20.0, 1000.0, 20.0, true, false, false, false },
            { "dc_bias", "DC Bias", "DC Bias",
              "Tube grid DC bias morphing base ratio (1.5:1 to 20:1) and knee width (18 dB to 2 dB)",
              0.0, 10.0, 2.0, false, false, false, false },
            { "output_gain", "Output", "Output",
              "Clean wet makeup trim after the tube gain cell, before Mix (-24 to +24 dB)",
              -24.0, 24.0, 0.0, false, false, true, false },
            { "ext_sc", "Ext SC", "Ext SC",
              "Request external sidechain key (separate from Key routing; falls back to internal when no key is routed)",
              0.0, 1.0, 0.0, false, false, false, true },
            { "mix", "Mix", "Mix",
              "Zero-latency phase-aligned parallel blend (0% dry to 100% wet; detector remains active at 0%)",
              0.0, 1.0, 1.0, false, false, false, false }
        }};

        [[nodiscard]] float columnCentreX (int visualCol) noexcept
        {
            return 70.5f + 117.0f * static_cast<float> (visualCol);
        }

        [[nodiscard]] int visualColumnForParam (int paramIndex) noexcept
        {
            for (int col = 0; col < 8; ++col)
                if (kVisualOrder[static_cast<size_t> (col)] == paramIndex)
                    return col;
            return 0;
        }

        // Pure semantic token-derived colour helpers (ZERO hardcoded hex or legacy colour constants)
        [[nodiscard]] bool isHighContrast() noexcept { return currentLook().id == "high-contrast"; }
        [[nodiscard]] juce::Colour pureLight() noexcept { return colour::pianoWhite.brighter (0.85f); }
        [[nodiscard]] juce::Colour pureDark() noexcept  { return colour::pianoBlack.darker (0.85f); }
        [[nodiscard]] juce::Colour hairlineCol() noexcept { return colour::raised.interpolatedWith (colour::text, 0.19f); }
        [[nodiscard]] juce::Colour strokeCol() noexcept   { return colour::raised.interpolatedWith (colour::text, 0.27f); }
        [[nodiscard]] juce::Colour ringTrackCol() noexcept { return colour::raised.interpolatedWith (colour::text, 0.26f); }

        [[nodiscard]] juce::Colour readableAccent (bool active) noexcept
        {
            const auto base = active ? colour::accent : colour::textDim;
            return base.interpolatedWith (colour::text, currentLook().dark ? 0.20f : 0.53f);
        }

        // Token-derived blue rack enamel anchor (derived from band4/band3 hue, adapted to Look & bypass)
        [[nodiscard]] juce::Colour rackBaseColour (bool bypassed) noexcept
        {
            const auto blueAnchor = colour::band4.interpolatedWith (colour::band3, 0.45f)
                                                 .withSaturation (0.92f)
                                                 .withBrightness (0.50f);
            if (isHighContrast())
                return blueAnchor.interpolatedWith (pureDark(), 0.72f);
            if (bypassed)
                return colour::pianoBlack.interpolatedWith (colour::pianoWhite, 0.23f)
                                         .interpolatedWith (blueAnchor, 0.22f);
            return blueAnchor.interpolatedWith (colour::raised, currentLook().dark ? 0.34f : 0.23f);
        }

        [[nodiscard]] juce::Colour scopeBgColour() noexcept
        {
            const auto blueAnchor = colour::band4.interpolatedWith (colour::band3, 0.45f)
                                                 .withSaturation (0.70f)
                                                 .withBrightness (0.45f);
            return colour::pianoBlack.interpolatedWith (blueAnchor, 0.14f).darker (0.12f);
        }

        [[nodiscard]] juce::Colour scopeRedColour() noexcept
        {
            return colour::danger.interpolatedWith (pureLight(), 0.18f);
        }

        [[nodiscard]] juce::Colour scopeBlueColour() noexcept
        {
            return colour::solo.interpolatedWith (pureLight(), 0.46f);
        }

        [[nodiscard]] juce::Colour hardwareKnobTop() noexcept
        {
            return colour::pianoBlack.interpolatedWith (colour::pianoWhite, 0.27f);
        }

        [[nodiscard]] juce::Colour hardwareKnobMid() noexcept
        {
            return colour::pianoBlack.interpolatedWith (colour::pianoWhite, 0.10f);
        }

        [[nodiscard]] juce::Colour hardwareKnobBot() noexcept
        {
            return colour::pianoBlack.darker (0.38f);
        }

        [[nodiscard]] juce::Colour hardwareSteelLight() noexcept
        {
            return colour::pianoWhite.brighter (0.38f);
        }

        [[nodiscard]] juce::Colour hardwareSteelMid() noexcept
        {
            return colour::pianoBlack.interpolatedWith (colour::pianoWhite, 0.40f);
        }

        [[nodiscard]] juce::Colour hardwareSteelDark() noexcept
        {
            return colour::pianoBlack.darker (0.42f);
        }

        [[nodiscard]] juce::Colour hardwareIvory() noexcept
        {
            return pureLight().interpolatedWith (colour::warning, 0.05f);
        }

        [[nodiscard]] juce::Point<float> polarPoint (float cx, float cy, float r, float degFromTop) noexcept
        {
            const float rad = degFromTop * kDegToRad;
            return { cx + r * std::sin (rad), cy - r * std::cos (rad) };
        }

        [[nodiscard]] juce::Point<float> meterEllipticalPoint (float ox, float oy, float u, float norm, float radialMul = 1.0f) noexcept
        {
            const float a = MrMuCompView::vuNormToAngleRad (norm);
            const float x = 412.0f + 305.0f * radialMul * std::sin (a);
            const float y = 252.0f - 114.0f * radialMul * std::cos (a);
            return { ox + x * u, oy + y * u };
        }

        [[nodiscard]] float readEffectParam (const model::Effect& e, const char* id, float fallback)
        {
            if (const auto it = e.params.find (id); it != e.params.end() && std::isfinite (it->second))
                return it->second;
            return fallback;
        }

        [[nodiscard]] std::map<std::string, float> captureParams (const model::Effect& e)
        {
            std::map<std::string, float> out;
            for (const auto& sp : dsp::mrMuComp::specs())
                out[sp.id] = readEffectParam (e, sp.id, sp.defaultValue);
            return out;
        }

        [[nodiscard]] std::map<std::string, float> defaultParamMap()
        {
            std::map<std::string, float> out;
            for (const auto& sp : dsp::mrMuComp::specs())
                out[sp.id] = sp.defaultValue;
            return out;
        }

        [[nodiscard]] bool paramsEqual (const std::map<std::string, float>& a, const std::map<std::string, float>& b)
        {
            for (const auto& sp : dsp::mrMuComp::specs())
            {
                const auto ia = a.find (sp.id);
                const auto ib = b.find (sp.id);
                const float va = (ia != a.end()) ? ia->second : sp.defaultValue;
                const float vb = (ib != b.end()) ? ib->second : sp.defaultValue;
                if (std::fabs (va - vb) > 1.0e-3f * std::max (1.0f, std::fabs (vb)))
                    return false;
            }
            return true;
        }

        [[nodiscard]] juce::String formatSignedDb (double db)
        {
            const double clean = std::abs (db) < 0.0005 ? 0.0 : db;
            const int decimals = (std::abs (clean * 10.0 - std::round (clean * 10.0)) > 0.005) ? 2 : 1;
            const juce::String prefix = (clean > 0.0005) ? "+" : "";
            return prefix + juce::String (clean, decimals) + " dB";
        }

        [[nodiscard]] juce::String formatCompactNumber (double v)
        {
            const double clean = std::abs (v) < 0.0005 ? 0.0 : v;
            const int decimals = (std::abs (clean * 10.0 - std::round (clean * 10.0)) > 0.005) ? 2 : 1;
            return juce::String (clean, decimals);
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, double& outVal, bool& hadKhz, bool& hadDb)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            hadKhz = s.contains ("khz") || (s.endsWith ("k") && s.length() > 1);
            hadDb = s.contains ("db");
            s = s.replace ("khz", "").replace ("hz", "").replace ("db", "").replace ("ms", "")
                 .replace ("%", "").replace ("+", "").trim();
            if (hadKhz && s.endsWith ("k"))
                s = s.dropLastCharacters (1).trim();
            if (s.isEmpty())
                return false;
            const std::string utf = s.toStdString();
            char* endPtr = nullptr;
            const double val = std::strtod (utf.c_str(), &endPtr);
            if (endPtr == utf.c_str() || ! std::isfinite (val))
                return false;
            while (*endPtr == ' ' || *endPtr == '\t')
                ++endPtr;
            if (*endPtr != '\0')
                return false;
            outVal = val;
            return true;
        }

        void drawChevronDown (juce::Graphics& g, juce::Point<float> centre, float size, juce::Colour col)
        {
            juce::Path p;
            const float halfW = size * 0.36f;
            const float halfH = size * 0.20f;
            p.startNewSubPath (centre.x - halfW, centre.y - halfH);
            p.lineTo          (centre.x,         centre.y + halfH);
            p.lineTo          (centre.x + halfW, centre.y - halfH);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.1f, size * 0.13f),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        void drawFloppySaveIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getCentreX() - 12.0f * s;
            const float oy = box.getCentreY() - 12.0f * s;
            auto pt = [&] (float x, float y) { return juce::Point<float> (ox + x * s, oy + y * s); };

            juce::Path p;
            p.startNewSubPath (pt (5.0f, 3.0f));
            p.lineTo (pt (17.0f, 3.0f));
            p.lineTo (pt (21.0f, 7.0f));
            p.lineTo (pt (21.0f, 19.0f));
            p.quadraticTo (pt (21.0f, 21.0f), pt (19.0f, 21.0f));
            p.lineTo (pt (5.0f, 21.0f));
            p.quadraticTo (pt (3.0f, 21.0f), pt (3.0f, 19.0f));
            p.lineTo (pt (3.0f, 5.0f));
            p.quadraticTo (pt (3.0f, 3.0f), pt (5.0f, 3.0f));
            p.closeSubPath();

            p.startNewSubPath (pt (8.0f, 3.0f));
            p.lineTo (pt (8.0f, 9.0f));
            p.lineTo (pt (16.0f, 9.0f));
            p.lineTo (pt (16.0f, 3.0f));

            p.startNewSubPath (pt (7.0f, 21.0f));
            p.lineTo (pt (7.0f, 13.0f));
            p.lineTo (pt (17.0f, 13.0f));
            p.lineTo (pt (17.0f, 21.0f));

            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (std::max (1.0f, 1.8f * s),
                                                   juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
        }

        void drawInfoCircleIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float cx = box.getCentreX();
            const float cy = box.getCentreY();
            const float r = 9.0f * s;
            const float stroke = std::max (1.0f, 1.8f * s);
            g.setColour (col);
            g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, stroke);
            const float dotR = std::max (0.9f, 1.0f * s);
            g.fillEllipse (cx - dotR, cy - 3.6f * s - dotR, dotR * 2.0f, dotR * 2.0f);
            g.drawLine (cx, cy - 0.5f * s, cx, cy + 4.2f * s, stroke);
        }

        void drawListDetailsIcon (juce::Graphics& g, juce::Rectangle<float> box, juce::Colour col)
        {
            const float s = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getCentreX() - 12.0f * s;
            const float oy = box.getCentreY() - 12.0f * s;
            const float stroke = std::max (1.0f, 1.8f * s);
            g.setColour (col);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 4.0f * s, 6.0f * s, 6.0f * s, 1.0f * s, stroke);
            g.drawRoundedRectangle (ox + 3.0f * s, oy + 14.0f * s, 6.0f * s, 6.0f * s, 1.0f * s, stroke);
            g.drawLine (ox + 13.0f * s, oy + 5.0f * s,  ox + 21.0f * s, oy + 5.0f * s,  stroke);
            g.drawLine (ox + 13.0f * s, oy + 9.0f * s,  ox + 18.0f * s, oy + 9.0f * s,  stroke);
            g.drawLine (ox + 13.0f * s, oy + 15.0f * s, ox + 21.0f * s, oy + 15.0f * s, stroke);
            g.drawLine (ox + 13.0f * s, oy + 19.0f * s, ox + 18.0f * s, oy + 19.0f * s, stroke);
        }

        void drawHardwareScrew (juce::Graphics& g, float cx, float cy, float u)
        {
            g.setColour (pureDark().withAlpha (0.50f));
            g.fillEllipse (cx - 6.5f * u, cy - 6.5f * u, 13.0f * u, 13.0f * u);

            const float sy = cy - 1.0f * u;
            const float r = 5.4f * u;
            juce::ColourGradient steelGrad (hardwareSteelLight(), cx, sy - r,
                                            hardwareSteelDark(), cx, sy + r, false);
            steelGrad.addColour (0.33, hardwareSteelMid());
            steelGrad.addColour (0.67, hardwareSteelDark());
            steelGrad.addColour (1.0,  hardwareSteelLight().darker (0.28f));
            g.setGradientFill (steelGrad);
            g.fillEllipse (cx - r, sy - r, r * 2.0f, r * 2.0f);

            g.setColour (hardwareSteelDark().withAlpha (0.8f));
            g.drawEllipse (cx - r, sy - r, r * 2.0f, r * 2.0f, std::max (0.6f, 0.6f * u));

            const float ir = 3.9f * u;
            g.setColour (hardwareKnobMid());
            g.fillEllipse (cx - ir, sy - ir, ir * 2.0f, ir * 2.0f);

            g.setColour (hardwareSteelLight().withAlpha (0.65f));
            g.drawLine (cx - 2.5f * u, sy + 1.6f * u, cx + 2.5f * u, sy - 1.6f * u, std::max (0.9f, 1.3f * u));
        }

        void drawToggleLever (juce::Graphics& g, float cx, float cy, float u, bool up, bool hovered)
        {
            const float sign = up ? -1.0f : 1.0f;

            // Cast drop shadow behind hex nut
            g.setColour (pureDark().withAlpha (0.62f));
            g.fillEllipse (cx - 25.0f * u, cy + 3.0f * u - 25.0f * u, 50.0f * u, 50.0f * u);

            // Chrome hex nut (r = 23*u)
            juce::Path hex;
            for (int j = 0; j < 6; ++j)
            {
                const auto p = polarPoint (cx, cy, 23.0f * u, 30.0f + static_cast<float> (j) * 60.0f);
                if (j == 0) hex.startNewSubPath (p);
                else        hex.lineTo (p);
            }
            hex.closeSubPath();

            juce::ColourGradient nutGrad (hardwareSteelLight().brighter (hovered ? 0.12f : 0.0f), cx, cy - 23.0f * u,
                                          hardwareSteelLight().darker (0.28f), cx, cy + 23.0f * u, false);
            nutGrad.addColour (0.33, hardwareSteelMid());
            nutGrad.addColour (0.67, hardwareSteelDark());
            g.setGradientFill (nutGrad);
            g.fillPath (hex);
            g.setColour (pureDark());
            g.strokePath (hex, juce::PathStrokeType (std::max (0.9f, 1.3f * u)));

            // Concentric mounting collar rings
            const float r1 = 17.6f * u;
            g.setColour (hardwareKnobBot());
            g.fillEllipse (cx - r1, cy - r1, r1 * 2.0f, r1 * 2.0f);
            g.setColour (hardwareSteelLight().withAlpha (0.82f));
            g.drawEllipse (cx - r1, cy - r1, r1 * 2.0f, r1 * 2.0f, std::max (0.9f, 1.4f * u));

            const float r2 = 12.6f * u;
            juce::ColourGradient bushGrad (hardwareSteelLight(), cx, cy - r2,
                                           hardwareKnobBot(), cx, cy + r2, false);
            bushGrad.addColour (0.5, hardwareSteelMid());
            g.setGradientFill (bushGrad);
            g.fillEllipse (cx - r2, cy - r2, r2 * 2.0f, r2 * 2.0f);
            g.setColour (pureDark());
            g.drawEllipse (cx - r2, cy - r2, r2 * 2.0f, r2 * 2.0f, std::max (0.8f, 1.3f * u));

            const float r3 = 9.5f * u;
            g.setColour (pureDark());
            g.fillEllipse (cx - r3, cy - r3, r3 * 2.0f, r3 * 2.0f);

            // Chrome bat lever shaft + cast shadow
            const float tipY = cy + sign * 24.0f * u;
            auto drawShaft = [&] (float sx, float sy, float ex, float ey, float w, juce::Colour col)
            {
                juce::Path shaft;
                shaft.startNewSubPath (sx, sy);
                shaft.lineTo (ex, ey);
                g.setColour (col);
                g.strokePath (shaft, juce::PathStrokeType (std::max (1.2f, w),
                                                           juce::PathStrokeType::curved,
                                                           juce::PathStrokeType::rounded));
            };
            drawShaft (cx + 1.8f * u, cy + 2.0f * u, cx + 1.8f * u, tipY + 2.0f * u, 13.0f * u, pureDark().withAlpha (0.42f));
            drawShaft (cx, cy, cx, tipY, 13.0f * u, hardwareKnobTop().darker (0.35f));
            drawShaft (cx, cy, cx, tipY, 10.0f * u, hardwareSteelLight().darker (0.28f));
            drawShaft (cx - 2.5f * u, cy, cx - 2.5f * u, tipY, 2.3f * u, pureLight().withAlpha (0.92f));

            const float tipR = 5.5f * u;
            juce::ColourGradient tipGrad (hardwareSteelLight(), cx, tipY - tipR,
                                          hardwareKnobBot(), cx, tipY + tipR, false);
            tipGrad.addColour (0.5, hardwareSteelMid());
            g.setGradientFill (tipGrad);
            g.fillEllipse (cx - tipR, tipY - tipR, tipR * 2.0f, tipR * 2.0f);
            g.setColour (hardwareKnobBot());
            g.drawEllipse (cx - tipR, tipY - tipR, tipR * 2.0f, tipR * 2.0f, std::max (0.7f, 0.85f * u));
        }

        void drawJewelLamp (juce::Graphics& g, float cx, float cy, float u, juce::Colour lensCol)
        {
            const float outerR = 8.0f * u;
            const float innerR = 5.9f * u;
            g.setColour (hardwareKnobBot());
            g.fillEllipse (cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f);
            g.setColour (hardwareSteelLight().withAlpha (0.72f));
            g.drawEllipse (cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f, std::max (0.7f, 0.8f * u));

            g.setColour (lensCol);
            g.fillEllipse (cx - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f);

            const float specR = 1.9f * u;
            g.setColour (pureLight().withAlpha (0.60f));
            g.fillEllipse (cx - 1.5f * u - specR, cy - 1.8f * u - specR, specR * 2.0f, specR * 2.0f);
        }

        // Non-modal Help window tracker
        juce::Component::SafePointer<juce::DialogWindow>& muCompHelpWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }

        struct MuCompHelpPanel final : public juce::Component
        {
            explicit MuCompHelpPanel (const model::guides::Guide* guide)
            {
                if (guide != nullptr)
                {
                    titleText = juce::String::fromUTF8 (guide->title.c_str());
                    bodyText = juce::String::fromUTF8 (guide->summary.c_str()) + "\n\n";
                    for (size_t i = 0; i < guide->steps.size(); ++i)
                    {
                        bodyText += juce::String (static_cast<int> (i + 1)) + ". "
                                  + juce::String::fromUTF8 (guide->steps[i].title.c_str()) + "\n"
                                  + juce::String::fromUTF8 (guide->steps[i].body.c_str()) + "\n\n";
                    }
                }
                else
                {
                    titleText = "Mr MUComp " + utf8Middot() + " Vari-Mu tube compressor";
                    bodyText =
                        "Meter Views (Classic & Modern)\n"
                        "  Classic shows a single stereo-linked analog gain reduction needle on a warm backlit\n"
                        "  calibrated scale (0 dB right to -20 dB left, red zone -10 to -20 dB).\n"
                        "  Modern shows six seconds of history from the same stereo-linked detector: red is\n"
                        "  sampled wet gain reduction and blue follows the smoothed needle.\n"
                        "  The DSP gain cell can compress down to -30 dB; the analog needle stops at -20 dB\n"
                        "  (focusing the Linked GR readout exposes the raw reading whenever reduction exceeds -20 dB).\n"
                        "  Switching Classic / Modern is display-only and never alters audio, presets, or undo.\n\n"
                        "Controls & Signal Flow (0-sample latency)\n"
                        "  Input (-24 to +24 dB): Input drive into the ADAA input transformer.\n"
                        "  Threshold (0 to 10 dial; 0 to -40 dB): Clockwise lowers threshold for deeper GR.\n"
                        "  DC Bias (0 to 10): Sets the base ratio (1.5:1 to 20:1) and knee width (18 to 2 dB).\n"
                        "    Effective ratio increases progressively with over-threshold level.\n"
                        "  Time Constant (Positions 1-6):\n"
                        "    1: 0.2 ms atk / 0.3 s rel       2: 0.2 ms atk / 0.8 s rel\n"
                        "    3: 0.4 ms atk / 2.0 s rel       4: 0.8 ms atk / 5.0 s rel\n"
                        "    5: 0.4 ms atk / Auto (0.2 s + 2.0 s dual stage)\n"
                        "    6: 0.2 ms atk / Master (0.3 s + 2.0 s + 10.0 s three stage)\n"
                        "  SC Filter (20 to 1000 Hz log): Detector-only 12 dB/oct HPF (Off at or below 20.5 Hz).\n"
                        "  Ext SC & Key: Ext SC enables external sidechain detection separately from host Key routing.\n"
                        "    When Ext SC is On with no routed external key, 'No key' is shown and detection falls back\n"
                        "    to internal feedback.\n"
                        "  Output (-24 to +24 dB): Clean wet trim after the tube cell, before parallel Mix.\n"
                        "  Mix (0% to 100%): Zero-latency parallel blend. At 0% output is bit-exact dry while the\n"
                        "    detector can still monitor.\n"
                        "  I/O & Active: Both toggle the host insert bypass in sync with one undo step.\n\n"
                        "Editing & Keyboard Shortcuts\n"
                        "  Drag dials vertically; hold Shift for fine adjustment. Double-click or Delete resets.\n"
                        "  Arrow keys / PageUp / PageDown / Home / End adjust focused dials.\n"
                        "  Click or press Enter on any readout pill to type an exact value or pick a Time Constant.\n"
                        "  Press Escape to cancel an active drag, inline edit, or the Controls drawer.\n"
                        "  Use A / B and directional copy to compare settings while preserving bypass and Key routing.";
                }

                editor.setMultiLine (true);
                editor.setReadOnly (true);
                editor.setScrollbarsShown (true);
                editor.setCaretVisible (false);
                editor.setColour (juce::TextEditor::backgroundColourId, colour::canvas);
                editor.setColour (juce::TextEditor::textColourId, colour::text);
                editor.setColour (juce::TextEditor::outlineColourId, hairlineCol());
                editor.setFont (font (13.0f, Weight::regular));
                editor.setText (bodyText, false);
                addAndMakeVisible (editor);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                g.setColour (colour::text);
                g.setFont (font (16.0f, Weight::semibold));
                g.drawFittedText (titleText, getLocalBounds().reduced (16, 12).removeFromTop (24),
                                  juce::Justification::centredLeft, 1);
            }

            void resized() override
            {
                editor.setBounds (getLocalBounds().reduced (16, 14).withTrimmedTop (32));
            }

            juce::String titleText;
            juce::String bodyText;
            juce::TextEditor editor;
        };
    }

    // -----------------------------------------------------------------------------------------
    // ActionButton (Header & Footer interactive buttons, seamless or framed, Tabler/custom icons)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::ActionButton final : public juce::Button
    {
        enum class Kind { framed, seamless, flatFooter, abSegment, copyPair, keySelect, zoomSelect };

        ActionButton (MrMuCompView& o,
                      const juce::String& text,
                      const juce::String& tip,
                      Kind k = Kind::framed,
                      std::optional<tabler::Icon> ic = std::nullopt)
            : juce::Button (text.isNotEmpty() ? text : tip),
              owner (o),
              labelText (text),
              kind (k),
              icon (ic)
        {
            setWantsKeyboardFocus (true);
            setTitle (text.isNotEmpty() ? text : tip);
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
        }

        void setLabel (const juce::String& newText)
        {
            if (labelText != newText)
            {
                labelText = newText;
                setButtonText (newText);
                repaint();
            }
        }

        void setActiveStyle (bool active)
        {
            if (activeStyle != active)
            {
                activeStyle = active;
                setToggleState (active, juce::dontSendNotification);
                repaint();
            }
        }

        void setCustomGlyph (int g) noexcept { customGlyph = g; repaint(); } // 1=list, 2=save, 3=info

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const auto f = owner.computeFrame();
            const float u = f.u;
            const bool enabled = isEnabled();
            const float rad = std::clamp ((kind == Kind::abSegment ? 6.0f : (kind == Kind::framed || kind == Kind::copyPair ? 8.0f : 6.0f)) * u, 2.5f, 12.0f);

            juce::Colour bg = colour::control;
            juce::Colour border = strokeCol();
            juce::Colour ink = colour::text;
            juce::Colour iconCol = colour::textDim;

            if (kind == Kind::seamless)
            {
                bg = down ? colour::controlDown
                          : (highlighted ? colour::controlHover.withAlpha (0.65f) : colour::canvas.withAlpha (0.0f));
                border = colour::canvas.withAlpha (0.0f);
                ink = enabled ? colour::text : colour::textFaint;
                iconCol = ink;
            }
            else if (kind == Kind::flatFooter)
            {
                bg = down ? colour::controlDown.withAlpha (0.75f)
                          : (highlighted ? colour::controlHover.withAlpha (0.55f) : colour::canvas.withAlpha (0.0f));
                border = colour::canvas.withAlpha (0.0f);
                ink = enabled ? colour::text : colour::raised.interpolatedWith (colour::text, 0.54f);
                iconCol = enabled ? colour::textDim : ink;
            }
            else if (kind == Kind::zoomSelect)
            {
                bg = down ? colour::controlDown.withAlpha (0.75f)
                          : (highlighted ? colour::controlHover.withAlpha (0.55f) : colour::canvas.withAlpha (0.0f));
                border = colour::canvas.withAlpha (0.0f);
                ink = colour::text;
                iconCol = colour::textDim;
            }
            else if (kind == Kind::abSegment)
            {
                if (activeStyle)
                {
                    bg = down ? colour::accent.darker (0.12f)
                              : (highlighted ? colour::accent.brighter (0.06f) : colour::accent);
                    border = colour::canvas.withAlpha (0.0f);
                    ink = colour::onAccent;
                }
                else
                {
                    bg = down ? colour::controlDown
                              : (highlighted ? colour::controlHover.withAlpha (0.5f) : colour::canvas.withAlpha (0.0f));
                    border = colour::canvas.withAlpha (0.0f);
                    ink = colour::textDim;
                }
            }
            else
            {
                if (! enabled)
                {
                    bg = colour::raised;
                    border = hairlineCol();
                    ink = colour::raised.interpolatedWith (colour::text, 0.45f);
                }
                else if (activeStyle)
                {
                    bg = down ? colour::accent.darker (0.12f)
                              : (highlighted ? colour::accent.brighter (0.06f) : colour::accent);
                    border = colour::accent;
                    ink = colour::onAccent;
                    iconCol = colour::onAccent;
                }
                else if (down)
                {
                    bg = colour::controlDown;
                    border = colour::lineStrong;
                }
                else if (highlighted)
                {
                    bg = colour::controlHover;
                    border = colour::lineStrong;
                }
            }

            if (bg.getAlpha() > 0)
            {
                g.setColour (bg);
                g.fillRoundedRectangle (r, rad);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r, rad, 1.7f);
            }
            else if (border.getAlpha() > 0)
            {
                g.setColour (border);
                g.drawRoundedRectangle (r, rad, 1.0f);
            }

            if (kind == Kind::copyPair)
            {
                const juce::String fromLbl = owner.activeSlot == 0 ? "A" : "B";
                const juce::String toLbl   = owner.activeSlot == 0 ? "B" : "A";
                const float fs = std::clamp (14.0f * u, 9.0f, 22.0f);
                g.setColour (ink);
                g.setFont (font (fs, Weight::semibold));
                const float third = r.getWidth() / 3.0f;
                g.drawText (fromLbl, juce::Rectangle<float> (r.getX(), r.getY(), third, r.getHeight()).toNearestInt(),
                            juce::Justification::centred, false);
                g.drawText (toLbl, juce::Rectangle<float> (r.getRight() - third, r.getY(), third, r.getHeight()).toNearestInt(),
                            juce::Justification::centred, false);
                const float icSz = std::clamp (15.0f * u, 9.0f, 22.0f);
                tabler::draw (g, tabler::Icon::copyArrowRight, r.withSizeKeepingCentre (icSz, icSz), ink, 1.8f);
                return;
            }

            if (kind == Kind::keySelect)
            {
                const float fs = std::clamp ((f.small ? 15.0f : 13.0f) * u, 6.0f, 20.0f);
                const float chevSz = std::clamp (14.0f * u, 5.5f, 20.0f);
                const float padL = std::max (3.0f, 10.0f * u);
                const float chevX = r.getRight() - std::max (5.0f, 13.0f * u);
                drawChevronDown (g, { chevX, r.getCentreY() }, chevSz, colour::textDim);
                g.setColour (ink);
                g.setFont (font (fs, Weight::semibold));
                const juce::Rectangle<float> txtBox (r.getX() + padL, r.getY(),
                                                     std::max (1.0f, chevX - chevSz * 0.55f - (r.getX() + padL)),
                                                     r.getHeight());
                g.drawFittedText (labelText, txtBox.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
                return;
            }

            if (kind == Kind::zoomSelect)
            {
                const float fs = std::clamp ((f.small ? 16.0f : 13.0f) * u, 6.0f, 20.0f);
                const float icSz = std::clamp (17.0f * u, 6.5f, 24.0f);
                const float chevSz = std::clamp (14.0f * u, 5.5f, 20.0f);
                const float padL = std::max (2.0f, 8.0f * u);
                const juce::Rectangle<float> icBox (r.getX() + padL, r.getCentreY() - icSz * 0.5f, icSz, icSz);
                tabler::draw (g, tabler::Icon::zoomIn, icBox, iconCol, 1.8f);
                const float chevX = r.getRight() - std::max (4.5f, 12.0f * u);
                drawChevronDown (g, { chevX, r.getCentreY() }, chevSz, iconCol);
                g.setColour (ink);
                g.setFont (font (fs, Weight::semibold));
                const float textStart = icBox.getRight() + std::max (1.5f, 5.0f * u);
                const juce::Rectangle<float> txtBox (textStart, r.getY(),
                                                     std::max (1.0f, chevX - chevSz * 0.55f - textStart),
                                                     r.getHeight());
                g.drawFittedText (labelText, txtBox.toNearestInt(), juce::Justification::centredLeft, 1, 0.70f);
                return;
            }

            const float fontSize = std::clamp (((kind == Kind::abSegment) ? (f.small ? 16.0f : 14.0f)
                                              : (f.small ? 15.0f : 13.0f)) * u, 5.8f, 22.0f);
            const float iconSize = std::clamp ((kind == Kind::framed && labelText.isEmpty() ? 19.0f : 16.0f) * u, 6.2f, 26.0f);

            const bool hasGlyph = icon.has_value() || customGlyph > 0;
            if (hasGlyph && labelText.isEmpty())
            {
                const auto icBox = r.withSizeKeepingCentre (iconSize, iconSize);
                if (icon.has_value())
                    tabler::draw (g, *icon, icBox, iconCol, 1.8f);
                else if (customGlyph == 1)
                    drawListDetailsIcon (g, icBox, iconCol);
                else if (customGlyph == 2)
                    drawFloppySaveIcon (g, icBox, iconCol);
                else if (customGlyph == 3)
                    drawInfoCircleIcon (g, icBox, iconCol);
                return;
            }

            if (hasGlyph && labelText.isNotEmpty())
            {
                const float padL = std::max (2.0f, 8.0f * u);
                const float gap = std::max (2.0f, 5.0f * u);
                const juce::Rectangle<float> icBox (r.getX() + padL, r.getCentreY() - iconSize * 0.5f, iconSize, iconSize);
                if (icon.has_value())
                    tabler::draw (g, *icon, icBox, iconCol, 1.8f);
                else if (customGlyph == 1)
                    drawListDetailsIcon (g, icBox, iconCol);
                else if (customGlyph == 2)
                    drawFloppySaveIcon (g, icBox, iconCol);
                else if (customGlyph == 3)
                    drawInfoCircleIcon (g, icBox, iconCol);

                const juce::Rectangle<float> textArea (icBox.getRight() + gap, r.getY(),
                                                       std::max (1.0f, r.getRight() - (icBox.getRight() + gap) - std::max (1.5f, 4.0f * u)),
                                                       r.getHeight());
                g.setColour (ink);
                g.setFont (font (fontSize, Weight::semibold));
                g.drawFittedText (labelText, textArea.toNearestInt(), juce::Justification::centredLeft, 1, 0.70f);
                return;
            }

            g.setColour (ink);
            g.setFont (font (fontSize, kind == Kind::abSegment ? Weight::semibold : Weight::semibold));
            g.drawFittedText (labelText, getLocalBounds().reduced (std::max (1, juce::roundToInt (3.0f * u)), 0),
                              juce::Justification::centred, 1, 0.74f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMuCompView& owner;
        juce::String labelText;
        Kind kind;
        std::optional<tabler::Icon> icon;
        int customGlyph = 0;
        bool activeStyle = false;
    };

    // -----------------------------------------------------------------------------------------
    // PresetMenuButton (Unified preset capsule center: Search icon + Preset Name + Dirty * + Chevron)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::PresetMenuButton final : public juce::Button
    {
        explicit PresetMenuButton (MrMuCompView& o) : juce::Button ("Select preset"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Presets");
            setTooltip ("Select or search factory and user Mr MUComp presets (* indicates edited settings)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const auto f = owner.computeFrame();
            const float u = f.u;

            if (down || highlighted)
            {
                g.setColour (down ? colour::controlDown : colour::controlHover.withAlpha (0.65f));
                g.fillRect (r);
            }
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRect (r, 1.6f);
            }

            const float icSz = std::clamp (16.0f * u, 9.5f, 22.0f);
            const float chevSz = std::clamp (14.0f * u, 8.5f, 20.0f);
            const juce::Rectangle<float> searchBox (r.getX() + std::max (5.0f, 9.0f * u),
                                                    r.getCentreY() - icSz * 0.5f, icSz, icSz);
            tabler::draw (g, tabler::Icon::search, searchBox, colour::textDim, 1.8f);

            const float chevX = r.getRight() - std::max (8.0f, 16.0f * u);
            drawChevronDown (g, { chevX, r.getCentreY() }, chevSz, colour::textDim);

            juce::String name = owner.currentPresetName();
            if (name.isEmpty())
                name = "Init / Clean";
            const int maxChars = f.small ? 16 : 24;
            if (name.length() > maxChars)
                name = name.substring (0, maxChars - 1).trimEnd() + utf8Ellipsis();
            if (owner.isPresetDirty())
                name += " *";

            const float fs = std::clamp ((f.small ? 16.0f : (name.length() > 22 ? 11.8f : 13.0f)) * u, 8.5f, 20.0f);
            const juce::Rectangle<float> txtBox (searchBox.getRight() + std::max (4.0f, 8.0f * u), r.getY(),
                                                 std::max (1.0f, chevX - chevSz * 0.6f - (searchBox.getRight() + 8.0f * u)),
                                                 r.getHeight());
            g.setColour (colour::text);
            g.setFont (font (fs, Weight::semibold));
            g.drawText (name, txtBox.toNearestInt(), juce::Justification::centredLeft, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMuCompView& owner;
    };

    // -----------------------------------------------------------------------------------------
    // Header Active / Bypass Pill Switch (synced 1:1 with host e.bypassed and faceplate I/O)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::ActiveSwitch final : public juce::Button
    {
        explicit ActiveSwitch (MrMuCompView& o) : juce::Button ("Active"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Processing active");
            setTooltip ("Active / Bypassed: toggles Mr MUComp host bypass (synced with faceplate I/O switch)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const auto f = owner.computeFrame();
            const float u = f.u;
            const bool active = ! owner.isBypassed();

            const float trackW = std::clamp (48.0f * u, 24.0f, 96.0f);
            const float trackH = std::clamp (24.0f * u, 13.0f, 48.0f);
            const juce::Rectangle<float> track (r.getRight() - trackW - 2.0f * u,
                                                r.getCentreY() - trackH * 0.5f,
                                                trackW, trackH);
            const float trackRad = trackH * 0.5f;

            const juce::Rectangle<float> lblBox (r.getX(), r.getY(),
                                                 std::max (1.0f, track.getX() - r.getX() - std::max (4.0f, 9.0f * u)),
                                                 r.getHeight());
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((f.small ? 15.5f : 13.0f) * u, 8.2f, 22.0f), Weight::semibold));
            const juce::String txt = active ? "Active" : (f.small ? "Bypass" : "Bypassed");
            g.drawFittedText (txt, lblBox.toNearestInt(), juce::Justification::centredRight, 1, 0.78f);

            juce::Colour fill = active ? colour::accent : colour::control;
            if (down)
                fill = fill.darker (0.12f);
            else if (highlighted)
                fill = active ? fill.brighter (0.06f) : colour::controlHover;

            g.setColour (fill);
            g.fillRoundedRectangle (track, trackRad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::lineStrong);
            g.drawRoundedRectangle (track, trackRad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float thumbR = trackH * (8.2f / 24.0f);
            const float thumbCx = active ? (track.getRight() - trackH * 0.5f) : (track.getX() + trackH * 0.5f);
            g.setColour (active ? colour::onAccent : colour::textDim);
            g.fillEllipse (thumbCx - thumbR, track.getCentreY() - thumbR, thumbR * 2.0f, thumbR * 2.0f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMuCompView& owner;
    };

    // -----------------------------------------------------------------------------------------
    // Classic / Modern Display Mode Tab Button (Display-only: never alters audio/undo/presets)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::ModeTabButton final : public juce::Button
    {
        ModeTabButton (MrMuCompView& o, bool modernTab)
            : juce::Button (modernTab ? "Modern" : "Classic"), owner (o), isModern (modernTab)
        {
            setWantsKeyboardFocus (true);
            setTitle (modernTab ? "Modern 6-second gain reduction history" : "Classic analog gain reduction meter");
            setTooltip (modernTab
                ? "Modern view: 6-second timestamped wet GR & smoothed needle history (display-only)"
                : "Classic view: calibrated warm backlit stereo-linked GR needle (display-only)");
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const auto f = owner.computeFrame();
            const float u = f.u;
            const bool selected = (owner.isModernMeterView() == isModern);
            const auto rackMid = rackBaseColour (owner.isBypassed());

            const auto inner = r.reduced (std::max (1.5f, 3.0f * u));
            const float rad = std::clamp (6.0f * u, 2.5f, 10.0f);

            if (selected)
            {
                juce::Colour selBg = pureLight().interpolatedWith (colour::band4, 0.08f);
                if (down) selBg = selBg.darker (0.08f);
                g.setColour (selBg);
                g.fillRoundedRectangle (inner, rad);
            }
            else if (highlighted || down)
            {
                g.setColour (pureLight().withAlpha (down ? 0.14f : 0.08f));
                g.fillRoundedRectangle (inner, rad);
            }

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (inner, rad, 1.7f);
            }

            const juce::Colour ink = selected
                ? rackMid.darker (0.68f)
                : pureLight().interpolatedWith (colour::solo, 0.14f);
            g.setColour (ink);
            g.setFont (font (std::clamp ((f.small ? 17.0f : 15.0f) * u, 8.5f, 24.0f), Weight::semibold));
            g.drawFittedText (isModern ? "Modern" : "Classic", inner.toNearestInt(), juce::Justification::centred, 1, 0.80f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMuCompView& owner;
        bool isModern = false;
    };

    // -----------------------------------------------------------------------------------------
    // LinkedGrReadout (Focusable telemetry bay exposing exact status, silence/bypass & raw stop GR)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::LinkedGrReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit LinkedGrReadout (MrMuCompView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Linked Gain Reduction Readout");
        }

        void syncAccessibility()
        {
            const bool byp = owner.isBypassed();
            const float disp = owner.displayedReductionDb();
            const float raw = owner.rawReductionDb();
            const bool over = owner.isOverAnalogStop();
            juce::String tip;
            if (byp)
                tip = "Linked GR: Bypassed (0.0 dB) | Stereo linked | 0 samples latency";
            else if (over)
                tip = "Linked GR: " + MrMuCompView::formatGrDb (disp) + " (analog stop at -20.0 dB; raw wet GR "
                    + juce::String (raw, 1) + " dB) | Stereo linked | 0 samples latency";
            else if (std::fabs (disp) < 0.02f && raw >= -0.02f)
                tip = "Linked GR: Silence (0.0 dB) | Stereo linked | 0 samples latency";
            else
                tip = "Linked GR: " + MrMuCompView::formatGrDb (disp) + " | Stereo linked | 0 samples latency";
            setTooltip (tip);
            setDescription (tip);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const auto f = owner.computeFrame();
            const float u = f.u;
            const auto rackMid = rackBaseColour (owner.isBypassed());
            const float rad = std::clamp (8.0f * u, 3.0f, 12.0f);

            const auto bg = rackMid.interpolatedWith (pureDark(), 0.78f);
            const auto border = hasKeyboardFocus (false)
                ? colour::accent
                : rackMid.interpolatedWith (pureLight(), 0.28f);

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (border);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : std::max (0.8f, 0.9f * u));

            const bool byp = owner.isBypassed();
            const float disp = owner.displayedReductionDb();
            const float raw = owner.rawReductionDb();
            const bool over = owner.isOverAnalogStop();
            const bool silent = ! byp && std::fabs (disp) < 0.02f && raw >= -0.02f;

            juce::String headerStr = "LINKED GR";
            juce::Colour headerCol = pureLight().interpolatedWith (colour::solo, 0.25f);
            if (byp)
                headerStr = "BYPASSED";
            else if (over)
            {
                headerStr = hasKeyboardFocus (false)
                    ? ("RAW " + juce::String (raw, 1) + " dB")
                    : "ANALOG STOP";
                headerCol = colour::warning.interpolatedWith (pureLight(), 0.20f);
            }
            else if (silent)
                headerStr = "SILENCE";

            const auto topBand = juce::Rectangle<float> (r.getX() + 4.0f * u, r.getY() + 6.0f * u,
                                                         r.getWidth() - 8.0f * u, 20.0f * u);
            g.setColour (headerCol);
            auto hdrFont = font (std::clamp ((f.small ? 15.0f : 12.4f) * u, 7.8f, 20.0f), Weight::semibold)
                               .withExtraKerningFactor (0.10f);
            g.setFont (hdrFont);
            g.drawFittedText (headerStr, topBand.toNearestInt(), juce::Justification::centred, 1, 0.78f);

            const auto valBand = juce::Rectangle<float> (r.getX() + 4.0f * u, r.getY() + 28.0f * u,
                                                         r.getWidth() - 8.0f * u, r.getHeight() - 34.0f * u);
            const auto valCol = byp
                ? pureLight().withAlpha (0.72f)
                : colour::warning.interpolatedWith (pureLight(), 0.56f);
            g.setColour (valCol);
            g.setFont (monoFont (std::clamp ((f.small ? 28.0f : 27.0f) * u, 13.0f, 44.0f)));
            g.drawFittedText (MrMuCompView::formatGrDb (disp), valBand.toNearestInt(),
                              juce::Justification::centred, 1, 0.78f);
        }

        void focusGained (FocusChangeType) override { syncAccessibility(); repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMuCompView& owner;
    };

    // -----------------------------------------------------------------------------------------
    // HardwareToggle (Bat-handle chrome toggle lever + jewel lamp + caption for I/O and Ext SC)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::HardwareToggle final : public juce::Component, public juce::SettableTooltipClient
    {
        enum class Role { ioBypass, extSc };

        HardwareToggle (MrMuCompView& o, Role r) : owner (o), role (r)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (role == Role::ioBypass ? "I/O Bypass Switch" : "External Sidechain Switch");
        }

        void setState (bool up) noexcept
        {
            if (stateUp != up)
            {
                stateUp = up;
                repaint();
            }
        }
        [[nodiscard]] bool getState() const noexcept { return stateUp; }

        std::function<void()> onToggle;

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const auto f = owner.computeFrame();
            const float u = f.u;
            const float cx = b.getCentreX();

            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (b.reduced (1.0f), std::clamp (8.0f * u, 3.0f, 12.0f), 1.6f);
            }

            if (role == Role::ioBypass)
            {
                // Local bounds map design rect (42, 101, 75, 149):
                // I/O at y=119 (local 18), lever at y=169 (local 68), lamp at y=217 (local 116), ON/BYPASS at y=243 (local 142)
                const float ioY    = b.getY() + 14.0f * u;
                const float leverY = b.getY() + 68.0f * u;
                const float lampY  = b.getY() + 116.0f * u;
                const float capY   = b.getY() + 138.0f * u;

                g.setColour (pureLight().interpolatedWith (colour::solo, 0.08f));
                g.setFont (font (std::clamp ((f.small ? 18.0f : 15.0f) * u, 8.5f, 24.0f), Weight::semibold));
                g.drawFittedText ("I/O",
                                  juce::Rectangle<float> (b.getX(), ioY - 11.0f * u, b.getWidth(), 22.0f * u).toNearestInt(),
                                  juce::Justification::centred, 1, 0.85f);

                drawToggleLever (g, cx, leverY, u, stateUp, hovered);

                const auto lampCol = stateUp
                    ? colour::warning.interpolatedWith (pureLight(), 0.16f)
                    : hardwareSteelMid().darker (0.20f);
                drawJewelLamp (g, cx, lampY, u, lampCol);

                g.setColour (pureLight().interpolatedWith (colour::solo, 0.05f));
                g.setFont (font (std::clamp ((f.small ? 16.0f : 14.0f) * u, 8.0f, 22.0f), Weight::semibold));
                g.drawFittedText (stateUp ? "ON" : "BYPASS",
                                  juce::Rectangle<float> (b.getX(), capY - 10.0f * u, b.getWidth(), 20.0f * u).toNearestInt(),
                                  juce::Justification::centred, 1, 0.78f);
            }
            else
            {
                // Local bounds map design rect (655.5-47, 305, 94, 120):
                // lever at y=349 (local 44), lamp at y=386 (local 81), status text at y=416 (local 111)
                const float leverY = b.getY() + 44.0f * u;
                const float lampY  = b.getY() + 81.0f * u;
                const float capY   = b.getY() + 109.0f * u;

                drawToggleLever (g, cx, leverY, u, stateUp, hovered);

                const bool active = ! owner.isBypassed();
                const bool hasKey = owner.hasValidExternalKey();
                const bool noKey = stateUp && ! hasKey;
                juce::Colour lampCol = hardwareSteelMid().darker (0.28f);
                if (stateUp && active)
                    lampCol = noKey ? colour::warning.interpolatedWith (pureLight(), 0.12f)
                                    : colour::success.interpolatedWith (pureLight(), 0.18f);
                drawJewelLamp (g, cx, lampY, u, lampCol);

                g.setColour (noKey ? colour::warning : colour::text);
                g.setFont (font (std::clamp ((f.small ? 17.0f : 14.7f) * u, 8.0f, 22.0f), Weight::semibold));
                g.drawFittedText (owner.extScStatusText(),
                                  juce::Rectangle<float> (b.getX(), capY - 11.0f * u, b.getWidth(), 22.0f * u).toNearestInt(),
                                  juce::Justification::centred, 1, 0.78f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            grabKeyboardFocus();
            if (onToggle)
                onToggle();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey || k == juce::KeyPress::returnKey)
            {
                if (onToggle)
                    onToggle();
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMuCompView& owner;
        Role role;
        bool stateUp = false;
        bool hovered = false;
    };

    // -----------------------------------------------------------------------------------------
    // RotaryDial (v5.1 Vari-Mu hardware dial: knurled continuous & 6-pos stepped pointer)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::RotaryDial final : public juce::Component, public juce::SettableTooltipClient
    {
        RotaryDial (MrMuCompView& o, int idx)
            : owner (o), paramIndex (idx), spec (kParamUiSpecs[static_cast<size_t> (idx)]), value (spec.defaultVal)
        {
            setWantsKeyboardFocus (true);
            setTitle (spec.label);
            setTooltip (spec.tooltip);
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            setRepaintsOnMouseActivity (true);
        }

        [[nodiscard]] double getValue() const noexcept { return value; }
        [[nodiscard]] bool isDragging() const noexcept { return dragging; }

        void setValue (double nextVal, bool notify = false)
        {
            double clamped = std::clamp (nextVal, spec.minVal, spec.maxVal);
            if (spec.stepped)
                clamped = std::clamp (std::round (clamped), spec.minVal, spec.maxVal);
            if (std::abs (clamped - value) <= 1.0e-7)
                return;
            value = clamped;
            updateDynamicTooltip();
            repaint();
            if (notify && onValueChange)
                onValueChange (value);
        }

        void updateDynamicTooltip()
        {
            juce::String tip = juce::String (spec.label) + " " + utf8Middot() + " "
                             + owner.formattedParamValue (paramIndex, false);
            if (paramIndex == kDcBiasIdx)
            {
                const float kneeDb = dsp::mrMuComp::dcBiasKneeDb (static_cast<float> (value));
                tip += " base ratio " + utf8Middot() + " " + juce::String (kneeDb, 1) + " dB knee";
            }
            else if (paramIndex == kTimeConstantIdx)
            {
                const int idx = std::clamp (juce::roundToInt (value), 0, 5);
                tip += " " + utf8Middot() + " " + juce::String (kTimeAttackMs[static_cast<size_t> (idx)], 1) + " ms attack";
            }
            tip += " " + utf8Middot() + " Shift for fine " + utf8Middot() + " Double-click resets";
            setTooltip (tip);
            setDescription (tip);
        }

        [[nodiscard]] double normalized() const noexcept
        {
            if (spec.maxVal <= spec.minVal)
                return 0.0;
            if (spec.logarithmic && spec.minVal > 0.0)
            {
                const double c = std::clamp (value, spec.minVal, spec.maxVal);
                return std::clamp (std::log (c / spec.minVal) / std::log (spec.maxVal / spec.minVal), 0.0, 1.0);
            }
            return std::clamp ((value - spec.minVal) / (spec.maxVal - spec.minVal), 0.0, 1.0);
        }

        [[nodiscard]] double fromNormalized (double norm) const noexcept
        {
            const double t = std::clamp (norm, 0.0, 1.0);
            if (spec.logarithmic && spec.minVal > 0.0)
                return spec.minVal * std::pow (spec.maxVal / spec.minVal, t);
            const double raw = spec.minVal + t * (spec.maxVal - spec.minVal);
            return spec.stepped ? std::clamp (std::round (raw), spec.minVal, spec.maxVal) : raw;
        }

        std::function<void()> onDragStart;
        std::function<void()> onDragEnd;
        std::function<void (double)> onValueChange;
        std::function<void()> onOpenInlineEdit;

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds().toFloat();
            const float cx = b.getCentreX();
            const float cy = b.getCentreY();
            const auto f = owner.computeFrame();
            const float u = f.u;
            const float r = (spec.stepped ? 29.0f : 32.0f) * u;
            const bool active = ! owner.isBypassed();
            const juce::Colour accentCol = active ? colour::accent : colour::textDim;

            const float angleDeg = kDialStartDeg + static_cast<float> (normalized()) * kDialSweepDeg;
            const float angleRad = angleDeg * kDegToRad;
            const float startRad = kDialStartDeg * kDegToRad;
            const float endRad   = kDialEndDeg * kDegToRad;

            // Dark recessed bezel well (r - 1)
            const float wellR = r - 1.0f * u;
            g.setColour (hardwareKnobBot());
            g.fillEllipse (cx - wellR, cy - wellR, wellR * 2.0f, wellR * 2.0f);
            g.setColour (pureDark());
            g.drawEllipse (cx - wellR, cy - wellR, wellR * 2.0f, wellR * 2.0f, std::max (0.8f, 1.3f * u));

            // Full track arc
            juce::Path trackArc;
            trackArc.addCentredArc (cx, cy, r, r, 0.0f, startRad, endRad, true);
            g.setColour (ringTrackCol());
            g.strokePath (trackArc, juce::PathStrokeType (std::max (1.6f, 3.45f * u),
                                                          juce::PathStrokeType::curved,
                                                          juce::PathStrokeType::rounded));

            // Active accent arc (bipolar from 0 deg; unipolar from -137 deg; omitted on stepped Time Constant)
            if (! spec.stepped)
            {
                const float zeroRad = spec.bipolar ? 0.0f : startRad;
                if (std::abs (angleRad - zeroRad) > 0.005f)
                {
                    juce::Path activeArc;
                    activeArc.addCentredArc (cx, cy, r, r, 0.0f,
                                             std::min (zeroRad, angleRad),
                                             std::max (zeroRad, angleRad), true);
                    g.setColour (accentCol);
                    g.strokePath (activeArc, juce::PathStrokeType (std::max (1.8f, 3.65f * u),
                                                                   juce::PathStrokeType::curved,
                                                                   juce::PathStrokeType::rounded));
                }
            }

            // Metallic outer rim (r * 0.89)
            const float rimR = r * 0.89f;
            juce::ColourGradient rimGrad (hardwareKnobTop().brighter (0.10f), cx, cy - rimR,
                                          hardwareKnobTop().darker (0.28f), cx, cy + rimR, false);
            rimGrad.addColour (0.33, hardwareKnobMid().darker (0.22f));
            rimGrad.addColour (0.67, hardwareKnobBot());
            g.setGradientFill (rimGrad);
            g.fillEllipse (cx - rimR, cy - rimR, rimR * 2.0f, rimR * 2.0f);

            // Radial dark charcoal knob body (r * 0.80)
            const float bodyR = r * 0.80f;
            juce::ColourGradient bodyGrad (hardwareKnobTop(), cx - bodyR * 0.12f, cy - bodyR * 0.44f,
                                           hardwareKnobBot(), cx + bodyR * 0.65f, cy + bodyR * 0.85f, true);
            bodyGrad.addColour (0.5, hardwareKnobMid());
            g.setGradientFill (bodyGrad);
            g.fillEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f);
            g.setColour (pureDark());
            g.drawEllipse (cx - bodyR, cy - bodyR, bodyR * 2.0f, bodyR * 2.0f, std::max (0.8f, 1.3f * u));

            // 28 knurling grooves on continuous knobs
            if (! spec.stepped && u >= 0.42f)
            {
                g.setColour (hardwareKnobBot().darker (0.2f));
                const float knurlStroke = std::max (0.8f, 1.65f * u);
                for (int j = 0; j < 28; ++j)
                {
                    const float deg = static_cast<float> (j) * (360.0f / 28.0f);
                    const auto p1 = polarPoint (cx, cy, r * 0.71f, deg);
                    const auto p2 = polarPoint (cx, cy, r * 0.82f, deg);
                    g.drawLine (p1.x, p1.y, p2.x, p2.y, knurlStroke);
                }
            }

            // Sculpted tapered pointer bar (matches SVG paths verbatim)
            {
                juce::Path pointer;
                if (spec.stepped)
                {
                    pointer.startNewSubPath (-4.0f * u, -25.0f * u);
                    pointer.lineTo          ( 4.0f * u, -25.0f * u);
                    pointer.lineTo          (10.0f * u,   7.0f * u);
                    pointer.quadraticTo     ( 8.0f * u,  17.0f * u, 0.0f, 19.0f * u);
                    pointer.quadraticTo     (-8.0f * u,  17.0f * u, -10.0f * u, 7.0f * u);
                    pointer.closeSubPath();
                }
                else
                {
                    pointer.startNewSubPath (-5.0f * u, -24.0f * u);
                    pointer.lineTo          ( 5.0f * u, -24.0f * u);
                    pointer.lineTo          (10.0f * u,  13.0f * u);
                    pointer.quadraticTo     ( 7.0f * u,  22.0f * u, 0.0f, 22.0f * u);
                    pointer.quadraticTo     (-7.0f * u,  22.0f * u, -10.0f * u, 13.0f * u);
                    pointer.closeSubPath();
                }

                const auto xform = juce::AffineTransform::rotation (angleRad).translated (cx, cy);
                juce::ColourGradient ptrGrad (hardwareKnobTop(), cx - 6.0f * u, cy - 12.0f * u,
                                              hardwareKnobBot(), cx + 8.0f * u, cy + 16.0f * u, true);
                ptrGrad.addColour (0.5, hardwareKnobMid());
                g.setGradientFill (ptrGrad);
                g.fillPath (pointer, xform);
                g.setColour (pureDark());
                g.strokePath (pointer, juce::PathStrokeType (std::max (0.9f, 1.6f * u)), xform);

                // Subtle left edge highlight
                juce::Path edgeHi;
                edgeHi.startNewSubPath (-4.0f * u, -21.0f * u);
                edgeHi.lineTo (-7.0f * u, 12.0f * u);
                g.setColour (hardwareSteelMid().withAlpha (0.85f));
                g.strokePath (edgeHi, juce::PathStrokeType (std::max (0.6f, 0.9f * u)), xform);

                // Crisp ivory pointer stripe
                juce::Path stripe;
                stripe.startNewSubPath (0.0f, -21.0f * u);
                stripe.lineTo (0.0f, -5.0f * u);
                g.setColour (hardwareIvory());
                g.strokePath (stripe, juce::PathStrokeType (std::max (1.6f, 3.6f * u),
                                                            juce::PathStrokeType::curved,
                                                            juce::PathStrokeType::rounded), xform);
            }

            // Accent indicator dot on arc track
            const auto dotPt = polarPoint (cx, cy, r, angleDeg);
            const float dotR = std::max (1.8f, (spec.stepped ? 3.7f : 3.1f) * u);
            g.setColour (accentCol);
            g.fillEllipse (dotPt.x - dotR, dotPt.y - dotR, dotR * 2.0f, dotR * 2.0f);
            g.setColour (colour::canvas);
            g.drawEllipse (dotPt.x - dotR, dotPt.y - dotR, dotR * 2.0f, dotR * 2.0f, std::max (0.7f, 1.0f * u));

            // Hover / keyboard focus ring
            if (hasKeyboardFocus (false) || hovered || dragging)
            {
                const float ringR = r + 5.0f * u;
                g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::accent.withAlpha (0.65f));
                g.drawEllipse (cx - ringR, cy - ringR, ringR * 2.0f, ringR * 2.0f,
                               hasKeyboardFocus (false) ? 1.8f : 1.2f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
            grabKeyboardFocus();
            dragging = true;
            gestureStarted = false;
            valueBeforeDrag = value;
            dragStartY = e.position.y;
            dragStartNorm = normalized();
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging)
                return;
            const float deltaY = dragStartY - e.position.y;
            if (! gestureStarted && std::abs (deltaY) < 2.0f)
                return;
            if (! gestureStarted)
            {
                gestureStarted = true;
                if (onDragStart)
                    onDragStart();
            }
            const float denom = e.mods.isShiftDown() ? 1296.0f : (spec.stepped ? 120.0f : 162.0f);
            const float scaleComp = std::max (0.4f, owner.computeFrame().u);
            const double nextNorm = std::clamp (dragStartNorm + static_cast<double> (deltaY / (denom * scaleComp)), 0.0, 1.0);
            const double nextVal = fromNormalized (nextNorm);
            if (std::abs (nextVal - value) > 1.0e-7)
            {
                value = nextVal;
                updateDynamicTooltip();
                if (onValueChange)
                    onValueChange (value);
                repaint();
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (! dragging)
                return;
            dragging = false;
            if (gestureStarted)
            {
                gestureStarted = false;
                if (onDragEnd)
                    onDragEnd();
            }
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (onDragStart) onDragStart();
            value = spec.defaultVal;
            updateDynamicTooltip();
            if (onValueChange) onValueChange (value);
            if (onDragEnd) onDragEnd();
            repaint();
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-5f)
                return;
            owner.stepKnobByKey (paramIndex, wheel.deltaY > 0.0f ? +1 : -1, e.mods.isShiftDown());
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey && dragging)
            {
                dragging = false;
                value = valueBeforeDrag;
                updateDynamicTooltip();
                if (onValueChange) onValueChange (value);
                if (gestureStarted)
                {
                    gestureStarted = false;
                    if (onDragEnd) onDragEnd();
                }
                repaint();
                return true;
            }
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (onOpenInlineEdit)
                    onOpenInlineEdit();
                return true;
            }
            if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
            {
                owner.commitKnobParam (paramIndex, spec.defaultVal, true);
                return true;
            }
            if (k == juce::KeyPress::homeKey)
            {
                owner.commitKnobParam (paramIndex, spec.minVal, true);
                return true;
            }
            if (k == juce::KeyPress::endKey)
            {
                owner.commitKnobParam (paramIndex, spec.maxVal, true);
                return true;
            }
            const bool fine = k.getModifiers().isShiftDown();
            if (k == juce::KeyPress::upKey || k == juce::KeyPress::rightKey)
            {
                owner.stepKnobByKey (paramIndex, +1, fine);
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepKnobByKey (paramIndex, -1, fine);
                return true;
            }
            if (k == juce::KeyPress::pageUpKey)
            {
                owner.stepKnobByKey (paramIndex, +10, fine);
                return true;
            }
            if (k == juce::KeyPress::pageDownKey)
            {
                owner.stepKnobByKey (paramIndex, -10, fine);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMuCompView& owner;
        int paramIndex;
        ParamUiSpec spec;
        double value = 0.0;
        double valueBeforeDrag = 0.0;
        double dragStartNorm = 0.0;
        float dragStartY = 0.0f;
        bool hovered = false;
        bool dragging = false;
        bool gestureStarted = false;
    };

    // -----------------------------------------------------------------------------------------
    // ValuePill (Editable monospace numeric readout / stepped choice popup)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::ValuePill final : public juce::Component, public juce::SettableTooltipClient
    {
        ValuePill (MrMuCompView& o, int idx)
            : owner (o), paramIndex (idx), spec (kParamUiSpecs[static_cast<size_t> (idx)])
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (juce::String ("Edit ") + spec.label);
            setTooltip (juce::String ("Click or press Enter to edit ") + spec.label);
        }

        void setDisplayText (const juce::String& t)
        {
            if (text != t)
            {
                text = t;
                setTooltip (juce::String ("Edit ") + spec.label + " " + utf8Middot() + " " + text);
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const auto f = owner.computeFrame();
            const float u = f.u;
            const float rad = std::clamp (5.0f * u, 2.5f, 9.0f);

            g.setColour (colour::canvas);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent
                                                  : (hovered ? colour::lineStrong : hairlineCol()));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const float baseFs = (f.small ? 16.4f : 14.5f) * u;
            const float fitFs = text.isNotEmpty()
                ? std::min (baseFs, (r.getWidth() - 4.0f * u) / (0.61f * static_cast<float> (text.length())))
                : baseFs;
            g.setColour (readableAccent (! owner.isBypassed()));
            g.setFont (monoFont (std::clamp (fitFs, 7.2f, 24.0f)));
            g.drawFittedText (text, getLocalBounds().reduced (std::max (1, juce::roundToInt (3.0f * u)), 0),
                              juce::Justification::centred, 1, 0.72f);
        }

        void resized() override
        {
            if (inlineEditor != nullptr && inlineEditor->isVisible())
                inlineEditor->setBounds (getLocalBounds().reduced (2, 1));
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
                return;
            }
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
                owner.stepKnobByKey (paramIndex, +1, k.getModifiers().isShiftDown());
                return true;
            }
            if (k == juce::KeyPress::downKey || k == juce::KeyPress::leftKey)
            {
                owner.stepKnobByKey (paramIndex, -1, k.getModifiers().isShiftDown());
                return true;
            }
            return false;
        }

        void activateEditor()
        {
            if (spec.stepped)
            {
                const int cur = owner.knobs[static_cast<size_t> (paramIndex)] != nullptr
                    ? std::clamp (juce::roundToInt (owner.knobs[static_cast<size_t> (paramIndex)]->getValue()), 0, 5)
                    : 0;
                juce::PopupMenu menu;
                for (int i = 0; i < 6; ++i)
                    menu.addItem (i + 1, kTimeFullDescriptions[static_cast<size_t> (i)], true, i == cur);
                juce::Component::SafePointer<MrMuCompView> safeOwner (&owner);
                menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                                    [safeOwner] (int chosen)
                                    {
                                        if (chosen >= 1 && chosen <= 6 && safeOwner != nullptr)
                                            safeOwner->commitKnobParam (kTimeConstantIdx, static_cast<double> (chosen - 1), true);
                                    });
                return;
            }

            if (inlineEditor == nullptr)
            {
                inlineEditor = std::make_unique<juce::TextEditor>();
                inlineEditor->setMultiLine (false);
                inlineEditor->setReturnKeyStartsNewLine (false);
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setBorder (juce::BorderSize<int> (0));
                inlineEditor->onReturnKey = [this] { commitIfChanged(); };
                inlineEditor->onEscapeKey = [this]
                {
                    escapeCancelled = true;
                    dismissEditor();
                };
                inlineEditor->onFocusLost = [this]
                {
                    if (! escapeCancelled && inlineEditor != nullptr && inlineEditor->isVisible())
                        commitIfChanged();
                };
                addChildComponent (*inlineEditor);
            }

            const float u = owner.computeFrame().u;
            inlineEditor->setFont (monoFont (std::clamp (13.5f * u, 8.2f, 20.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (2, 1));

            const double curVal = owner.knobs[static_cast<size_t> (paramIndex)] != nullptr
                                ? owner.knobs[static_cast<size_t> (paramIndex)]->getValue()
                                : spec.defaultVal;
            if (paramIndex == kMixIdx)
                initialEditText = juce::String (curVal * 100.0, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
            else if (paramIndex == kScFilterIdx)
                initialEditText = curVal <= 20.5 ? "Off" : juce::String (juce::roundToInt (curVal));
            else
                initialEditText = juce::String (curVal, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");

            escapeCancelled = false;
            inlineEditor->setText (initialEditText, false);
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

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

    private:
        void commitIfChanged()
        {
            if (inlineEditor == nullptr)
                return;
            const auto entered = inlineEditor->getText().trim();
            dismissEditor();
            if (entered.isEmpty() || entered == initialEditText.trim())
                return;
            (void) owner.commitValueText (paramIndex, entered);
        }

        MrMuCompView& owner;
        int paramIndex;
        ParamUiSpec spec;
        bool hovered = false;
        bool escapeCancelled = false;
        juce::String text;
        juce::String initialEditText;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // -----------------------------------------------------------------------------------------
    // ResizeHandle (Tabler resizeCorner grip: 50%-200% aspect-locked drag, double-click 100%)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrMuCompView& o) : owner (o)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize Mr MUComp window");
            setTooltip ("Drag to resize (50% - 200%). Double-click or press Enter to reset to 100%. Right-click for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float u = owner.computeFrame().u;
            const float icSz = std::clamp (18.0f * u, 11.0f, 28.0f);
            const auto col = (hovering || dragging || hasKeyboardFocus (false)) ? colour::accent : colour::textDim;
            tabler::draw (g, tabler::Icon::resizeCorner, r.withSizeKeepingCentre (icSz, icSz), col, 1.8f);
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (1.0f), 4.0f, 1.4f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu (e.getScreenPosition());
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrMuCompView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrMuCompView::baseHeight);
            const float next = MrMuCompView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            owner.liveDragScale = next;
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
            owner.repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (! dragging)
                return;
            dragging = false;
            owner.draggingScale = false;
            owner.repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrMuCompView::defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (owner.onScaleRequested)
                    owner.onScaleRequested (MrMuCompView::defaultScale);
                return true;
            }
            return false;
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        MrMuCompView& owner;
        bool hovering = false;
        bool dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // -----------------------------------------------------------------------------------------
    // ControlsDrawer (Scrollable inline drawer exposing all 8 canonical Mr MUComp parameters)
    // -----------------------------------------------------------------------------------------
    struct MrMuCompView::ControlsDrawer final : public juce::Component
    {
        struct ParamRow final : public juce::Component
        {
            ParamRow (MrMuCompView& o, int idx, const dsp::ParamSpec& s)
                : owner (o), paramIndex (idx), spec (s), toggle ("External", "Internal", colour::accent)
            {
                if (dsp::choiceCount (spec) > 0)
                {
                    for (int i = 0; i < 6; ++i)
                        choice.addItem (kTimeFullDescriptions[static_cast<size_t> (i)], i + 1);
                    choice.setTitle (spec.name);
                    choice.onChange = [this]
                    {
                        const int chosen = choice.getSelectedId() - 1;
                        if (chosen >= 0 && chosen <= 5)
                            owner.commitKnobParam (paramIndex, static_cast<double> (chosen), true);
                    };
                    addAndMakeVisible (choice);
                }
                else if (spec.toggle)
                {
                    toggle.setTitle (spec.name);
                    toggle.setClickingTogglesState (false);
                    toggle.onClick = [this] { owner.toggleExtSc(); };
                    addAndMakeVisible (toggle);
                }
                else
                {
                    slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                    slider.setRange (spec.min, spec.max, 0.0);
                    if (spec.logarithmic && spec.min > 0.0f)
                        slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (spec.min) * spec.max));
                    slider.setDoubleClickReturnValue (true, spec.defaultValue);
                    slider.setTitle (spec.name);
                    slider.onDragStart = [this]
                    {
                        owner.studio.checkpoint();
                        owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                                        owner.channel(), owner.effectId, spec.id, true);
                    };
                    slider.onDragEnd = [this]
                    {
                        owner.studio.automationGesture (model::AutomationTarget::effectParam,
                                                        owner.channel(), owner.effectId, spec.id, false);
                    };
                    slider.onValueChange = [this]
                    {
                        owner.commitKnobParam (paramIndex, slider.getValue(), false);
                    };
                    addAndMakeVisible (slider);
                }
            }

            void setValue (float v)
            {
                currentVal = v;
                if (dsp::choiceCount (spec) > 0)
                    choice.setSelectedId (std::clamp (juce::roundToInt (v), 0, 5) + 1, juce::dontSendNotification);
                else if (spec.toggle)
                    toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
                else if (! slider.isMouseButtonDown())
                    slider.setValue (static_cast<double> (v), juce::dontSendNotification);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds();
                g.setColour (hairlineCol().withAlpha (0.55f));
                g.fillRect (r.removeFromBottom (1));

                const int nameW = std::min (145, std::max (80, r.getWidth() / 3));
                const int valW  = std::min (116, std::max (72, r.getWidth() / 4));

                g.setColour (colour::text);
                g.setFont (font (12.0f, Weight::medium));
                g.drawFittedText (kParamUiSpecs[static_cast<size_t> (paramIndex)].label,
                                  r.removeFromLeft (nameW).reduced (6, 0),
                                  juce::Justification::centredLeft, 1, 0.78f);

                g.setColour (readableAccent (! owner.isBypassed()));
                g.setFont (monoFont (11.5f));
                const juce::String valStr = (paramIndex == kExtScIdx)
                    ? owner.extScStatusText()
                    : owner.formattedParamValue (paramIndex, false);
                g.drawFittedText (valStr, r.removeFromRight (valW).reduced (6, 0),
                                  juce::Justification::centredRight, 1, 0.78f);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                const int nameW = std::min (145, std::max (80, r.getWidth() / 3));
                const int valW  = std::min (116, std::max (72, r.getWidth() / 4));
                r.removeFromLeft (nameW + 4);
                r.removeFromRight (valW + 4);
                if (dsp::choiceCount (spec) > 0)
                    choice.setBounds (r.reduced (2, 4));
                else if (spec.toggle)
                    toggle.setBounds (r.withSizeKeepingCentre (std::min (104, std::max (58, r.getWidth())), 24));
                else
                    slider.setBounds (r.reduced (2, 4));
            }

            MrMuCompView& owner;
            int paramIndex;
            dsp::ParamSpec spec;
            float currentVal = 0.0f;
            juce::Slider slider;
            PillSwitch toggle;
            juce::ComboBox choice;
        };

        struct RowContainer final : public juce::Component
        {
            static constexpr int rowH = 32;
            juce::OwnedArray<ParamRow> rows;

            void layoutRows (int width)
            {
                const int w = std::max (200, width);
                int y = 0;
                for (auto* r : rows)
                {
                    r->setBounds (0, y, w, rowH);
                    y += rowH;
                }
                setSize (w, std::max (rowH, y));
            }
        };

        explicit ControlsDrawer (MrMuCompView& o)
            : owner (o), container (std::make_unique<RowContainer>())
        {
            setWantsKeyboardFocus (true);
            setTitle ("Mr MUComp Controls");

            closeBtn.setTooltip ("Close controls list (Esc)");
            closeBtn.onClick = [this] { owner.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            const auto& specs = dsp::mrMuComp::specs();
            for (size_t i = 0; i < specs.size(); ++i)
            {
                auto* row = container->rows.add (new ParamRow (owner, static_cast<int> (i), specs[i]));
                container->addAndMakeVisible (row);
            }

            viewport.setViewedComponent (container.get(), false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
        }

        void refreshFromEffect (const model::Effect* e)
        {
            if (e == nullptr)
                return;
            for (auto* r : container->rows)
                r->setValue (readEffectParam (*e, r->spec.id, r->spec.defaultValue));
        }

        void syncAutomatedValues (Studio& st, int ch, model::Id fxId)
        {
            if (ch < 0)
                return;
            for (auto* r : container->rows)
                if (const auto v = st.automatedValue (model::AutomationTarget::effectParam, ch, fxId, r->spec.id))
                    r->setValue (*v);
        }

        [[nodiscard]] int rowCount() const noexcept { return container->rows.size(); }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (r, 10.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.5f);

            auto hdr = getLocalBounds().reduced (12, 8).removeFromTop (24);
            g.setColour (colour::text);
            g.setFont (font (13.5f, Weight::semibold));
            g.drawFittedText ("Mr MUComp " + utf8Middot() + " Controls (" + juce::String (rowCount()) + ")",
                              hdr.withTrimmedRight (68), juce::Justification::centredLeft, 1, 0.78f);

            g.setColour (hairlineCol());
            g.fillRect (10, 38, std::max (1, getWidth() - 20), 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (12, 8).removeFromTop (24);
            closeBtn.setBounds (hdr.removeFromRight (60));
            auto body = getLocalBounds().reduced (10, 8).withTrimmedTop (34);
            viewport.setBounds (body);
            container->layoutRows (std::max (200, body.getWidth() - viewport.getScrollBarThickness() - 2));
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

        MrMuCompView& owner;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<RowContainer> container;
    };

    // -----------------------------------------------------------------------------------------
    // Static Helpers: Scale Persistence, Calibration, Ballistics & Formatting
    // -----------------------------------------------------------------------------------------
    float MrMuCompView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrMuCompDefaultScale, defaultScale));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrMuCompView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrMuCompDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrMuCompView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrMuCompDefaultScale);
        props.saveIfNeeded();
    }

    float MrMuCompView::grDbToVuNorm (float grDb) noexcept
    {
        struct Knot { float db; float norm; };
        constexpr std::array<Knot, 9> knots {{
            { -20.0f, 0.00f },
            { -15.0f, 0.12f },
            { -10.0f, 0.27f },
            {  -7.0f, 0.41f },
            {  -5.0f, 0.54f },
            {  -3.0f, 0.68f },
            {  -2.0f, 0.78f },
            {  -1.0f, 0.89f },
            {   0.0f, 1.00f }
        }};
        if (! std::isfinite (grDb))
            return 1.0f;
        const float clamped = std::clamp (grDb, -20.0f, 0.0f);
        for (size_t i = 0; i + 1 < knots.size(); ++i)
        {
            if (clamped <= knots[i + 1].db)
            {
                const float span = knots[i + 1].db - knots[i].db;
                const float frac = span > 1.0e-6f ? (clamped - knots[i].db) / span : 0.0f;
                return knots[i].norm + frac * (knots[i + 1].norm - knots[i].norm);
            }
        }
        return 1.0f;
    }

    float MrMuCompView::vuNormToAngleRad (float norm) noexcept
    {
        return -0.68f + 1.34f * std::clamp (norm, 0.0f, 1.0f);
    }

    float MrMuCompView::smoothMeterStep (float currentDb, float rawProcessorDb, bool active) noexcept
    {
        const float safeCurrent = std::isfinite (currentDb) ? std::clamp (currentDb, -20.0f, 0.0f) : 0.0f;
        float target = 0.0f;
        if (active && std::isfinite (rawProcessorDb))
            target = std::clamp (rawProcessorDb, -20.0f, 0.0f);
        const float coeff = (target < safeCurrent) ? 0.65f : 0.18f;
        float next = safeCurrent + (target - safeCurrent) * coeff;
        if (std::fabs (next) < 0.02f && target >= -0.02f)
            next = 0.0f;
        return std::clamp (next, -20.0f, 0.0f);
    }

    juce::String MrMuCompView::formatGrDb (float grDb)
    {
        if (! std::isfinite (grDb) || std::fabs (grDb) < 0.05f)
            return "0.0 dB";
        return juce::String (grDb, 1) + " dB";
    }

    int MrMuCompView::chooseHistorySpanDb (float deepestAbsDb) noexcept
    {
        if (! std::isfinite (deepestAbsDb) || deepestAbsDb <= 8.0f)
            return 8;
        if (deepestAbsDb <= 16.0f)
            return 16;
        if (deepestAbsDb <= 20.0f)
            return 20;
        return 32;
    }

    // -----------------------------------------------------------------------------------------
    // Construction & Lifetime
    // -----------------------------------------------------------------------------------------
    MrMuCompView::MrMuCompView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        // Header controls
        prevPresetButton = std::make_unique<ActionButton> (*this, "", "Previous preset",
                                                           ActionButton::Kind::seamless, tabler::Icon::chevronLeft);
        prevPresetButton->onClick = [this] { stepPreset (-1); };
        addAndMakeVisible (*prevPresetButton);

        presetMenuButton = std::make_unique<PresetMenuButton> (*this);
        presetMenuButton->onClick = [this] { openPresetDropdown (*presetMenuButton); };
        addAndMakeVisible (*presetMenuButton);

        nextPresetButton = std::make_unique<ActionButton> (*this, "", "Next preset",
                                                           ActionButton::Kind::seamless, tabler::Icon::chevronRight);
        nextPresetButton->onClick = [this] { stepPreset (1); };
        addAndMakeVisible (*nextPresetButton);

        restorePresetButton = std::make_unique<ActionButton> (*this, "", "Restore active preset in current bank",
                                                              ActionButton::Kind::framed, tabler::Icon::restore);
        restorePresetButton->onClick = [this] { restoreActivePreset(); };
        addAndMakeVisible (*restorePresetButton);

        slotAButton = std::make_unique<ActionButton> (*this, "A", "Compare Bank A (Undo-safe)", ActionButton::Kind::abSegment);
        slotAButton->onClick = [this] { selectSlot (0); };
        slotAButton->setActiveStyle (true);
        addAndMakeVisible (*slotAButton);

        slotBButton = std::make_unique<ActionButton> (*this, "B", "Compare Bank B (Undo-safe)", ActionButton::Kind::abSegment);
        slotBButton->onClick = [this] { selectSlot (1); };
        addAndMakeVisible (*slotBButton);

        abCopyButton = std::make_unique<ActionButton> (*this, "A -> B", "Copy Bank A settings to Bank B", ActionButton::Kind::copyPair);
        abCopyButton->onClick = [this] { copyActiveSlotToOther(); };
        addAndMakeVisible (*abCopyButton);

        activeSwitch = std::make_unique<ActiveSwitch> (*this);
        activeSwitch->onClick = [this] { toggleBypass(); };
        addAndMakeVisible (*activeSwitch);

        // Rack faceplate controls
        ioToggle = std::make_unique<HardwareToggle> (*this, HardwareToggle::Role::ioBypass);
        ioToggle->setTooltip ("I/O Bypass Switch: Up = Active, Down = Bypassed (synced with Active header switch)");
        ioToggle->onToggle = [this] { toggleBypass(); };
        addAndMakeVisible (*ioToggle);

        classicModeButton = std::make_unique<ModeTabButton> (*this, false);
        classicModeButton->onClick = [this] { setModernMeterView (false); };
        addAndMakeVisible (*classicModeButton);

        modernModeButton = std::make_unique<ModeTabButton> (*this, true);
        modernModeButton->onClick = [this] { setModernMeterView (true); };
        addAndMakeVisible (*modernModeButton);

        linkedGrReadout = std::make_unique<LinkedGrReadout> (*this);
        addAndMakeVisible (*linkedGrReadout);

        // Lower 8-column controls (indexed by canonical ParamSpec 0..7)
        for (int i = 0; i < 8; ++i)
        {
            if (i == kExtScIdx)
            {
                extScToggle = std::make_unique<HardwareToggle> (*this, HardwareToggle::Role::extSc);
                extScToggle->setTooltip (kParamUiSpecs[kExtScIdx].tooltip);
                extScToggle->onToggle = [this] { toggleExtSc(); };
                addAndMakeVisible (*extScToggle);
                continue;
            }

            auto dial = std::make_unique<RotaryDial> (*this, i);
            const char* pid = kParamUiSpecs[static_cast<size_t> (i)].paramId;
            dial->onDragStart = [this, pid]
            {
                studio.checkpoint();
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, pid, true);
            };
            dial->onDragEnd = [this, pid]
            {
                studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, pid, false);
            };
            dial->onValueChange = [this, i, pid] (double v)
            {
                const float fv = static_cast<float> (v);
                edit ([pid, fv] (model::Effect& e) { e.params[pid] = fv; }, false);
                abSlots[static_cast<size_t> (activeSlot)][pid] = fv;
                refreshReadouts();
                if (const auto* e = effect())
                    updatePresetIndicator (captureParams (*e));
                repaint();
            };
            dial->onOpenInlineEdit = [this, i]
            {
                if (readouts[static_cast<size_t> (i)] != nullptr)
                    readouts[static_cast<size_t> (i)]->activateEditor();
            };
            addAndMakeVisible (*dial);
            knobs[static_cast<size_t> (i)] = std::move (dial);

            auto pill = std::make_unique<ValuePill> (*this, i);
            addAndMakeVisible (*pill);
            readouts[static_cast<size_t> (i)] = std::move (pill);
        }

        // Footer controls
        controlsButton = std::make_unique<ActionButton> (*this, "Controls " + utf8Middot() + " 8",
                                                         "Open full parameter list (all 8 controls)",
                                                         ActionButton::Kind::framed);
        controlsButton->setCustomGlyph (1);
        controlsButton->onClick = [this] { setControlsDrawerOpen (! isControlsDrawerOpen()); };
        addAndMakeVisible (*controlsButton);

        initButton = std::make_unique<ActionButton> (*this, "Init", "Load Init / Clean starting point",
                                                     ActionButton::Kind::flatFooter);
        initButton->onClick = [this] { applyPresetByIndex (0); };
        addAndMakeVisible (*initButton);

        saveButton = std::make_unique<ActionButton> (*this, "Save", "Save current Mr MUComp settings as a user preset",
                                                     ActionButton::Kind::flatFooter);
        saveButton->setCustomGlyph (2);
        saveButton->onClick = [this] { promptSaveUserPreset(); };
        addAndMakeVisible (*saveButton);

        deleteButton = std::make_unique<ActionButton> (*this, "Delete",
                                                       "Delete selected user preset (factory presets are read-only)",
                                                       ActionButton::Kind::flatFooter);
        deleteButton->setEnabled (false);
        deleteButton->onClick = [this] { deleteSelectedUserPreset(); };
        addAndMakeVisible (*deleteButton);

        helpButton = std::make_unique<ActionButton> (*this, "Help", "Open Mr MUComp control guide and shortcuts",
                                                     ActionButton::Kind::flatFooter);
        helpButton->setCustomGlyph (3);
        helpButton->onClick = [this] { showHelpDialog(); };
        addAndMakeVisible (*helpButton);

        keyButton = std::make_unique<ActionButton> (*this, "Key " + utf8Middot() + " Internal",
                                                    "Select external sidechain Key source (separate from Ext SC switch)",
                                                    ActionButton::Kind::keySelect);
        keyButton->onClick = [this] { showKeyMenu (*keyButton); };
        addAndMakeVisible (*keyButton);

        zoomButton = std::make_unique<ActionButton> (*this, "100%",
                                                     "Change interface scale (50% - 200%) or save default size",
                                                     ActionButton::Kind::zoomSelect);
        zoomButton->onClick = [this] { showScaleMenu (zoomButton->getScreenBounds().getBottomLeft()); };
        addAndMakeVisible (*zoomButton);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        controlsDrawer->setVisible (false);
        addChildComponent (*controlsDrawer);

        // Explicit keyboard tab order following left-to-right visual flow
        int order = 1;
        ioToggle->setExplicitFocusOrder (order++);
        classicModeButton->setExplicitFocusOrder (order++);
        modernModeButton->setExplicitFocusOrder (order++);
        linkedGrReadout->setExplicitFocusOrder (order++);
        for (const int pIdx : kVisualOrder)
        {
            if (pIdx == kExtScIdx)
            {
                extScToggle->setExplicitFocusOrder (order++);
            }
            else
            {
                knobs[static_cast<size_t> (pIdx)]->setExplicitFocusOrder (order++);
                readouts[static_cast<size_t> (pIdx)]->setExplicitFocusOrder (order++);
            }
        }
        controlsButton->setExplicitFocusOrder (order++);
        keyButton->setExplicitFocusOrder (order++);
        zoomButton->setExplicitFocusOrder (order++);
        resizeHandle->setExplicitFocusOrder (order++);

        setSize (baseWidth, baseHeight);
        reloadPresets();
        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrMuCompView::~MrMuCompView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    MrMuCompView::LayoutFrame MrMuCompView::computeFrame() const noexcept
    {
        LayoutFrame f;
        f.s = currentScale();
        f.u = std::min (static_cast<float> (getWidth()) / kDesignW,
                        static_cast<float> (getHeight()) / kDesignH);
        if (! std::isfinite (f.u) || f.u <= 0.0f)
            f.u = 0.75f;
        f.drawW = kDesignW * f.u;
        f.drawH = kDesignH * f.u;
        f.ox = (static_cast<float> (getWidth())  - f.drawW) * 0.5f;
        f.oy = (static_cast<float> (getHeight()) - f.drawH) * 0.5f;
        f.small = f.s < 0.85f;
        return f;
    }

    model::Effect* MrMuCompView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrMuCompView::effect() const { return studio.project().findEffect (effectId); }

    int MrMuCompView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    void MrMuCompView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    // -----------------------------------------------------------------------------------------
    // Public State, Routing, Bypass, A/B, Presets & Telemetry Helpers
    // -----------------------------------------------------------------------------------------
    void MrMuCompView::setModernMeterView (bool modern)
    {
        if (modernView == modern)
            return;
        modernView = modern;
        invalidateStaticCaches();
        classicModeButton->repaint();
        modernModeButton->repaint();
        repaint (cachedMeterDirtyRect.isEmpty() ? getLocalBounds() : cachedMeterDirtyRect);
    }

    int MrMuCompView::historyValidCount() const noexcept
    {
        if (previewActive && ! previewHistory.empty())
            return static_cast<int> (previewHistory.size());
        return static_cast<int> (historyCount);
    }

    juce::String MrMuCompView::currentPresetName() const
    {
        if (activePresetName.isNotEmpty())
            return activePresetName;
        if (lastLoadedPresetName.isNotEmpty())
            return lastLoadedPresetName;
        return "Custom";
    }

    bool MrMuCompView::canDeleteCurrentPreset() const noexcept
    {
        return activePresetIndex >= 0
            && static_cast<size_t> (activePresetIndex) < presetEntries.size()
            && ! presetEntries[static_cast<size_t> (activePresetIndex)].readOnly
            && presetEntries[static_cast<size_t> (activePresetIndex)].file.existsAsFile();
    }

    bool MrMuCompView::isControlsDrawerOpen() const noexcept
    {
        return controlsDrawer != nullptr && controlsDrawer->isVisible();
    }

    void MrMuCompView::setControlsDrawerOpen (bool open)
    {
        if (controlsDrawer == nullptr)
            return;
        if (open)
            controlsDrawer->refreshFromEffect (effect());
        controlsDrawer->setVisible (open);
        controlsButton->setActiveStyle (open);
        if (open)
        {
            controlsDrawer->toFront (false);
            controlsDrawer->grabKeyboardFocus();
        }
        resized();
        repaint();
    }

    int MrMuCompView::controlsDrawerParamCount() const noexcept
    {
        return controlsDrawer != nullptr ? controlsDrawer->rowCount() : 0;
    }

    juce::String MrMuCompView::channelContextText() const
    {
        const int ch = channel();
        if (ch < 0)
            return {};
        if (ch == 0)
            return "Master";
        return "Ch " + juce::String (ch);
    }

    bool MrMuCompView::hasValidExternalKey() const noexcept
    {
        const int selfCh = channel();
        if (selfCh <= 0 || sidechainChannel <= 0 || sidechainChannel == selfCh)
            return false;
        const auto& mixer = studio.project().mixer;
        if (sidechainChannel >= static_cast<int> (mixer.size()))
            return false;
        auto test = studio.project();
        if (auto* t = test.findEffect (effectId))
            t->sidechain = -1;
        return test.canRoute (sidechainChannel, selfCh);
    }

    juce::String MrMuCompView::keyButtonText() const
    {
        const juce::String prefix = "Key " + utf8Middot() + " ";
        if (sidechainChannel <= 0 || channel() <= 0)
            return prefix + "Internal";
        const auto& mixer = studio.project().mixer;
        if (sidechainChannel < static_cast<int> (mixer.size()))
        {
            const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (sidechainChannel)].name.c_str()).trim();
            if (name.isNotEmpty())
                return prefix + "Ch " + juce::String (sidechainChannel) + " " + name;
        }
        return prefix + "Ch " + juce::String (sidechainChannel);
    }

    juce::String MrMuCompView::extScStatusText() const
    {
        if (! extScOn)
            return "Internal";
        if (hasValidExternalKey())
            return "Ch " + juce::String (sidechainChannel);
        return "No key";
    }

    juce::String MrMuCompView::formattedParamValue (int paramIndex, bool compact) const
    {
        double v = kParamUiSpecs[static_cast<size_t> (std::clamp (paramIndex, 0, 7))].defaultVal;
        if (paramIndex == kExtScIdx)
            return extScStatusText();
        if (knobs[static_cast<size_t> (paramIndex)] != nullptr)
            v = knobs[static_cast<size_t> (paramIndex)]->getValue();

        switch (paramIndex)
        {
            case kInputGainIdx:
            case kOutputGainIdx:
                return formatSignedDb (v);
            case kThresholdIdx:
            {
                const juce::String dialStr = formatCompactNumber (v);
                if (compact)
                    return dialStr;
                const float tDb = dsp::mrMuComp::thresholdDb (static_cast<float> (v));
                const juce::String dbStr = (std::fabs (tDb) < 0.05f) ? "0.0dB" : (juce::String (tDb, 1) + "dB");
                return dialStr + "  " + dbStr;
            }
            case kDcBiasIdx:
            {
                const juce::String dialStr = formatCompactNumber (v);
                if (compact)
                    return dialStr;
                const float ratio = dsp::mrMuComp::dcBiasRatio (static_cast<float> (v));
                return dialStr + "  " + juce::String (ratio, 1) + ":1";
            }
            case kTimeConstantIdx:
            {
                const int idx = std::clamp (juce::roundToInt (v), 0, 5);
                return juce::String (idx + 1) + " " + utf8Middot() + " " + kTimeShortLabels[static_cast<size_t> (idx)];
            }
            case kScFilterIdx:
                return v <= 20.5 ? "Off" : (juce::String (juce::roundToInt (v)) + " Hz");
            case kMixIdx:
                return juce::String (juce::roundToInt (v * 100.0)) + "%";
            default:
                return formatCompactNumber (v);
        }
    }

    bool MrMuCompView::commitValueText (int paramIndex, const juce::String& text)
    {
        if (paramIndex < 0 || paramIndex >= 8 || paramIndex == kExtScIdx)
            return false;

        const auto trimmed = text.trim();
        if (trimmed.isEmpty())
            return false;

        const auto lower = trimmed.toLowerCase();
        if (paramIndex == kScFilterIdx && (lower == "off" || lower == "bypass"))
        {
            commitKnobParam (kScFilterIdx, 20.0, true);
            return true;
        }

        double parsed = 0.0;
        bool hadKhz = false;
        bool hadDb = false;
        if (! parseNumericInput (trimmed, parsed, hadKhz, hadDb))
            return false;

        if (paramIndex == kTimeConstantIdx)
        {
            // Accept displayed position 1..6 (snap to stored 0..5)
            const double pos1To6 = std::clamp (std::round (parsed), 1.0, 6.0);
            commitKnobParam (kTimeConstantIdx, pos1To6 - 1.0, true);
            return true;
        }
        if (paramIndex == kScFilterIdx)
        {
            if (hadKhz)
                parsed *= 1000.0;
            commitKnobParam (kScFilterIdx, std::clamp (parsed, 20.0, 1000.0), true);
            return true;
        }
        if (paramIndex == kThresholdIdx)
        {
            // Accept either dial 0..10 or negative dB -40..0 dB
            if (parsed < 0.0 || hadDb)
                parsed = std::clamp (-parsed / 4.0, 0.0, 10.0);
            commitKnobParam (kThresholdIdx, std::clamp (parsed, 0.0, 10.0), true);
            return true;
        }
        if (paramIndex == kMixIdx)
        {
            const double frac = (parsed > 1.0 || trimmed.contains ("%")) ? (parsed * 0.01) : parsed;
            commitKnobParam (kMixIdx, std::clamp (frac, 0.0, 1.0), true);
            return true;
        }

        const auto& sp = kParamUiSpecs[static_cast<size_t> (paramIndex)];
        commitKnobParam (paramIndex, std::clamp (parsed, sp.minVal, sp.maxVal), true);
        return true;
    }

    void MrMuCompView::toggleBypass()
    {
        edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true);
    }

    void MrMuCompView::toggleExtSc()
    {
        const float next = extScOn ? 0.0f : 1.0f;
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "ext_sc", true);
        edit ([next] (model::Effect& e) { e.params["ext_sc"] = next; }, false);
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, "ext_sc", false);
        abSlots[static_cast<size_t> (activeSlot)]["ext_sc"] = next;
        if (next >= 0.5f && ! hasValidExternalKey())
            studio.setMessage ("Mr MUComp: No external key routed - falling back to internal detector.");
    }

    void MrMuCompView::setSidechainChannel (int ch)
    {
        const int selfCh = channel();
        if (ch > 0)
        {
            if (selfCh <= 0 || ch == selfCh || ch >= static_cast<int> (studio.project().mixer.size()))
                return;
            auto test = studio.project();
            if (auto* t = test.findEffect (effectId))
                t->sidechain = -1;
            if (! test.canRoute (ch, selfCh))
                return;
        }
        edit ([ch] (model::Effect& e) { e.sidechain = ch > 0 ? ch : -1; }, true);
    }

    void MrMuCompView::commitKnobParam (int paramIndex, double value, bool withCheckpoint)
    {
        if (paramIndex < 0 || paramIndex >= 8 || paramIndex == kExtScIdx)
            return;
        const auto& sp = kParamUiSpecs[static_cast<size_t> (paramIndex)];
        double next = std::clamp (value, sp.minVal, sp.maxVal);
        if (sp.stepped)
            next = std::clamp (std::round (next), sp.minVal, sp.maxVal);

        const float fv = static_cast<float> (next);
        if (withCheckpoint)
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.paramId, true);
        }
        if (knobs[static_cast<size_t> (paramIndex)] != nullptr)
            knobs[static_cast<size_t> (paramIndex)]->setValue (next, false);
        edit ([pid = sp.paramId, fv] (model::Effect& e) { e.params[pid] = fv; }, false);
        if (withCheckpoint)
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp.paramId, false);
        abSlots[static_cast<size_t> (activeSlot)][sp.paramId] = fv;
        refreshReadouts();
        if (const auto* e = effect())
            updatePresetIndicator (captureParams (*e));
        repaint();
    }

    void MrMuCompView::stepKnobByKey (int paramIndex, int dir, bool fine)
    {
        if (paramIndex < 0 || paramIndex >= 8 || paramIndex == kExtScIdx || knobs[static_cast<size_t> (paramIndex)] == nullptr)
            return;
        const double cur = knobs[static_cast<size_t> (paramIndex)]->getValue();
        double step = fine ? 0.01 : 0.1;
        if (paramIndex == kTimeConstantIdx)
            step = 1.0;
        else if (paramIndex == kScFilterIdx)
            step = fine ? 1.0 : 5.0;
        else if (paramIndex == kMixIdx)
            step = fine ? 0.001 : 0.01;
        else if (paramIndex == kInputGainIdx || paramIndex == kOutputGainIdx)
            step = fine ? 0.1 : 0.5;
        const int signedDir = (dir >= 10) ? 10 : (dir <= -10 ? -10 : (dir > 0 ? 1 : -1));
        commitKnobParam (paramIndex, cur + static_cast<double> (signedDir) * step, true);
    }

    void MrMuCompView::selectSlot (int targetSlot)
    {
        targetSlot = std::clamp (targetSlot, 0, 1);
        auto* e = effect();
        if (e == nullptr || targetSlot == activeSlot)
            return;

        if (! abInitialized)
        {
            const auto snap = captureParams (*e);
            abSlots[0] = snap;
            abSlots[1] = snap;
            abInitialized = true;
        }

        abSlots[static_cast<size_t> (activeSlot)] = captureParams (*e);
        activeSlot = targetSlot;

        const juce::ScopedValueSetter<bool> guard (switchingSlot, true);
        const auto targetParams = abSlots[static_cast<size_t> (activeSlot)];
        edit ([&targetParams] (model::Effect& fx)
        {
            for (const auto& [k, v] : targetParams)
                fx.params[k] = v;
        }, true);

        studio.setMessage (activeSlot == 0 ? "Mr MUComp: switched to Bank A." : "Mr MUComp: switched to Bank B.");
    }

    void MrMuCompView::copyActiveSlotToOther()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        const auto snap = captureParams (*e);
        abSlots[static_cast<size_t> (activeSlot)] = snap;
        abSlots[static_cast<size_t> (1 - activeSlot)] = snap;
        abInitialized = true;
        studio.setMessage (activeSlot == 0 ? "Mr MUComp: copied Bank A to Bank B."
                                           : "Mr MUComp: copied Bank B to Bank A.");
    }

    void MrMuCompView::restoreActivePreset()
    {
        const int target = (lastLoadedPresetIndex >= 0 && static_cast<size_t> (lastLoadedPresetIndex) < presetEntries.size())
            ? lastLoadedPresetIndex
            : 0;
        applyPresetByIndex (target);
    }

    void MrMuCompView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrMuComp);

        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrMuComp))
        {
            PresetEntry entry;
            entry.name = juce::String::fromUTF8 (p.name.c_str());
            entry.group = juce::String::fromUTF8 (p.group.c_str());
            entry.description = juce::String::fromUTF8 (p.description.c_str());
            entry.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrMuComp, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = vals[i];
            presetEntries.push_back (std::move (entry));
        }

        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrMuComp))
        {
            if (u.type != dsp::EffectType::mrMuComp)
                continue;
            PresetEntry entry;
            entry.name = u.name;
            entry.group = "User";
            entry.readOnly = false;
            entry.file = u.file;
            const auto vals = effectPresets::valuesFor (u);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                entry.params[specs[i].id] = vals[i];
            presetEntries.push_back (std::move (entry));
        }
    }

    void MrMuCompView::applyPresetByIndex (int idx)
    {
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;

        const auto& chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetIndex = idx;
        lastLoadedPresetName = chosen.name;

        edit ([params = chosen.params] (model::Effect& fx)
        {
            for (const auto& [k, v] : params)
                fx.params[k] = v;
        }, true);
        studio.setMessage ("Mr MUComp preset: " + chosen.name);
    }

    void MrMuCompView::stepPreset (int delta)
    {
        reloadPresets();
        if (presetEntries.empty() || effect() == nullptr)
            return;

        const int count = static_cast<int> (presetEntries.size());
        const int anchorIdx = (activePresetIndex >= 0 && activePresetIndex < count)
                                  ? activePresetIndex
                                  : ((lastLoadedPresetIndex >= 0 && lastLoadedPresetIndex < count) ? lastLoadedPresetIndex : -1);
        int nextIdx = 0;
        if (anchorIdx >= 0)
            nextIdx = (anchorIdx + delta + count) % count;
        else
            nextIdx = delta > 0 ? 0 : (count - 1);

        applyPresetByIndex (nextIdx);
    }

    void MrMuCompView::openPresetDropdown (juce::Component& anchor)
    {
        reloadPresets();
        juce::PopupMenu menu;
        menu.addItem (9001, "Open Preset Browser (Search & Audition)...");
        menu.addSeparator();

        bool addedFactory = false;
        bool addedUser = false;
        for (size_t i = 0; i < presetEntries.size(); ++i)
        {
            const auto& entry = presetEntries[i];
            if (entry.readOnly && ! addedFactory)
            {
                menu.addSectionHeader ("Factory Presets (Read-Only)");
                addedFactory = true;
            }
            else if (! entry.readOnly && ! addedUser)
            {
                menu.addSeparator();
                menu.addSectionHeader ("User Presets");
                addedUser = true;
            }
            const juce::String itemLabel = entry.group.isNotEmpty()
                ? (entry.name + "  [" + entry.group + "]")
                : entry.name;
            menu.addItem (static_cast<int> (i) + 1, itemLabel, true, static_cast<int> (i) == activePresetIndex);
        }

        juce::Component::SafePointer<MrMuCompView> safe (this);
        juce::Component::SafePointer<juce::Component> safeAnchor (&anchor);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe, safeAnchor] (int chosen)
                            {
                                if (safe == nullptr || chosen == 0)
                                    return;
                                if (chosen == 9001)
                                {
                                    if (safeAnchor != nullptr)
                                        EffectPresetView::open (safe->studio, safe->effectId, *safeAnchor);
                                    return;
                                }
                                safe->applyPresetByIndex (chosen - 1);
                            });
    }

    void MrMuCompView::promptSaveUserPreset()
    {
        if (effect() == nullptr)
            return;
        auto* w = new juce::AlertWindow ("Save Mr MUComp Preset",
                                         "Saves current Mr MUComp settings to your user preset library.",
                                         juce::MessageBoxIconType::NoIcon);
        const juce::String suggested = lastLoadedPresetName.isNotEmpty()
            ? (lastLoadedPresetName + " Custom")
            : juce::String ("My MUComp");
        w->addTextEditor ("name", suggested);
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = juce::Component::SafePointer<MrMuCompView> (this), w] (int result)
            {
                if (safe != nullptr && result == 1)
                    (void) safe->saveUserPresetByName (w->getTextEditorContents ("name"));
            }), true);
    }

    bool MrMuCompView::saveUserPresetByName (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return false;

        const juce::String name = rawName.trim();
        if (name.isEmpty())
        {
            studio.setMessage ("Mr MUComp: preset name cannot be empty.");
            return false;
        }

        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrMuComp;
        p.name = name;
        for (const auto& sp : dsp::mrMuComp::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = (it != live.end()) ? it->second : sp.defaultValue;
        }

        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrMuComp);
        const auto saved = effectPresets::save (folder, p);
        if (saved.failed())
        {
            studio.setMessage (saved.getErrorMessage());
            return false;
        }

        lastLoadedPresetName = name;
        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr MUComp: saved user preset " + name + ".");
        return true;
    }

    bool MrMuCompView::deleteCurrentUserPreset()
    {
        if (! canDeleteCurrentPreset())
        {
            studio.setMessage ("Mr MUComp: factory presets are read-only and cannot be deleted.");
            return false;
        }

        const auto entry = presetEntries[static_cast<size_t> (activePresetIndex)];
        const bool removed = entry.file.moveToTrash() || entry.file.deleteFile();
        if (removed)
        {
            activePresetIndex = -1;
            lastLoadedPresetIndex = -1;
            lastLoadedPresetName.clear();
            reloadPresets();
            studio.saveBrowserLibrary();
            refresh();
            studio.setMessage ("Mr MUComp: deleted user preset " + entry.name + ".");
        }
        return removed;
    }

    void MrMuCompView::deleteSelectedUserPreset()
    {
        if (! canDeleteCurrentPreset())
        {
            studio.setMessage ("Mr MUComp: factory presets are read-only and cannot be deleted.");
            return;
        }

        const auto entry = presetEntries[static_cast<size_t> (activePresetIndex)];
        juce::AlertWindow::showOkCancelBox (
            juce::MessageBoxIconType::QuestionIcon,
            "Delete User Preset",
            "Delete user preset \"" + entry.name + "\"? Songs using it keep their settings.",
            "Delete", "Cancel", this,
            juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrMuCompView> (this)] (int ok)
            {
                if (ok == 1 && safe != nullptr)
                    (void) safe->deleteCurrentUserPreset();
            }));
    }

    void MrMuCompView::updatePresetIndicator (const std::map<std::string, float>& liveParams)
    {
        int matched = -1;
        for (size_t i = 0; i < presetEntries.size(); ++i)
        {
            if (paramsEqual (liveParams, presetEntries[i].params))
            {
                matched = static_cast<int> (i);
                break;
            }
        }

        if (matched >= 0)
        {
            activePresetIndex = matched;
            lastLoadedPresetIndex = matched;
            activePresetName = presetEntries[static_cast<size_t> (matched)].name;
            lastLoadedPresetName = activePresetName;
            presetDirty = false;
        }
        else
        {
            activePresetIndex = -1;
            activePresetName.clear();
            const bool isFactoryDefault = paramsEqual (liveParams, defaultParamMap());
            presetDirty = ! isFactoryDefault || lastLoadedPresetName.isNotEmpty();
        }

        const bool canDel = canDeleteCurrentPreset();
        deleteButton->setEnabled (canDel);
        deleteButton->setTooltip (canDel ? ("Delete user preset \"" + activePresetName + "\"")
                                         : "Only user presets can be deleted (factory presets are read-only)");
        presetMenuButton->repaint();
    }

    void MrMuCompView::showKeyMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const int selfCh = channel();
        menu.addSectionHeader (selfCh > 0 ? ("Sidechain Key for Ch " + juce::String (selfCh))
                                          : "Sidechain Key (Master insert)");
        menu.addItem (1, "Internal (No external key)", true, sidechainChannel <= 0);

        const auto& mixer = studio.project().mixer;
        for (int c = 1; c < static_cast<int> (mixer.size()); ++c)
        {
            if (c == selfCh)
                continue;
            auto test = studio.project();
            if (auto* t = test.findEffect (effectId))
                t->sidechain = -1;
            const bool allowed = selfCh > 0 && test.canRoute (c, selfCh);
            const auto name = juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str()).trim();
            const juce::String label = "Ch " + juce::String (c) + (name.isNotEmpty() ? (" " + name) : juce::String());
            menu.addItem (c + 1, label, allowed, sidechainChannel == c);
        }

        juce::Component::SafePointer<MrMuCompView> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe] (int chosen)
                            {
                                if (safe == nullptr || chosen == 0)
                                    return;
                                safe->setSidechainChannel (chosen == 1 ? -1 : (chosen - 1));
                            });
    }

    void MrMuCompView::showScaleMenu (juce::Point<int> screenPoint)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        const int curPct = juce::roundToInt (cur * 100.0f);
        const int defPct = juce::roundToInt (loadDefaultScale() * 100.0f);

        menu.addSectionHeader ("Mr MUComp Size (" + juce::String (curPct) + "%)");
        constexpr std::array<int, 6> presets { 50, 75, 100, 125, 150, 200 };
        for (const int pct : presets)
            menu.addItem (pct, juce::String (pct) + "%", true, std::abs (curPct - pct) <= 2);

        menu.addSeparator();
        menu.addItem (1001, "Set current size (" + juce::String (curPct) + "%) as default for Mr MUComp");
        menu.addItem (1002, "Reset Mr MUComp default size to 100% (currently " + juce::String (defPct) + "%)", defPct != 100);

        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPoint.x, screenPoint.y, 1, 1 }),
                            [safe = juce::Component::SafePointer<MrMuCompView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1001)
                                    MrMuCompView::saveDefaultScale (safe->currentScale());
                                else if (result == 1002)
                                {
                                    MrMuCompView::resetDefaultScale();
                                    if (safe->onScaleRequested)
                                        safe->onScaleRequested (MrMuCompView::defaultScale);
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) * 0.01f);
                            });
    }

    void MrMuCompView::showHelpDialog()
    {
        if (auto* existing = muCompHelpWindow().getComponent())
        {
            existing->toFront (true);
            return;
        }

        const auto* guide = guides::find ("mr-mucomp");
        auto content = std::make_unique<MuCompHelpPanel> (guide);
        content->setSize (520, 440);

        juce::DialogWindow::LaunchOptions opts;
        opts.dialogTitle = "Mr MUComp Help";
        opts.dialogBackgroundColour = colour::panel;
        opts.content.setOwned (content.release());
        opts.escapeKeyTriggersCloseButton = true;
        opts.useNativeTitleBar = true;
        opts.resizable = true;

        auto* win = opts.launchAsync();
        muCompHelpWindow() = win;
        if (win != nullptr)
            centreWindowOnActiveMonitor (*win, this);
    }

    // -----------------------------------------------------------------------------------------
    // Model Refresh & 30 Hz Lock-Free Telemetry + 6-Second History Ring
    // -----------------------------------------------------------------------------------------
    void MrMuCompView::projectChanged() { refresh(); }

    void MrMuCompView::libraryChanged()
    {
        reloadPresets();
        if (const auto* e = effect())
            updatePresetIndicator (captureParams (*e));
    }

    void MrMuCompView::refreshReadouts()
    {
        const bool compact = computeFrame().small;
        for (int i = 0; i < 8; ++i)
        {
            if (i == kExtScIdx)
                continue;
            if (readouts[static_cast<size_t> (i)] != nullptr)
                readouts[static_cast<size_t> (i)]->setDisplayText (formattedParamValue (i, compact));
            if (knobs[static_cast<size_t> (i)] != nullptr)
                knobs[static_cast<size_t> (i)]->updateDynamicTooltip();
        }
    }

    void MrMuCompView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            resetMeterHistory();
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        const auto liveParams = captureParams (*e);
        if (! abInitialized)
        {
            abSlots[0] = liveParams;
            abSlots[1] = liveParams;
            activeSlot = 0;
            abInitialized = true;
        }
        else if (! switchingSlot)
        {
            abSlots[static_cast<size_t> (activeSlot)] = liveParams;
        }

        const bool prevBypassed = bypassed;
        bypassed = e->bypassed;
        sidechainChannel = e->sidechain;
        extScOn = readEffectParam (*e, "ext_sc", 0.0f) >= 0.5f;

        if (bypassed != prevBypassed)
        {
            invalidateStaticCaches();
            if (bypassed)
            {
                lastRawGrDb = 0.0f;
                reductionDb = 0.0f;
            }
        }

        ioToggle->setState (! bypassed);
        extScToggle->setState (extScOn);
        extScToggle->setTooltip (juce::String ("Ext SC ") + utf8Middot() + " " + extScStatusText()
                                 + (extScOn && ! hasValidExternalKey() ? " (falling back to internal detector)" : ""));
        activeSwitch->repaint();

        slotAButton->setActiveStyle (activeSlot == 0);
        slotBButton->setActiveStyle (activeSlot == 1);
        abCopyButton->setTooltip (activeSlot == 0 ? "Copy Bank A settings to Bank B"
                                                  : "Copy Bank B settings to Bank A");
        abCopyButton->repaint();

        keyButton->setLabel (keyButtonText());
        zoomButton->setLabel (juce::String (juce::roundToInt (currentScale() * 100.0f)) + "%");

        for (int i = 0; i < 8; ++i)
        {
            if (i == kExtScIdx || knobs[static_cast<size_t> (i)] == nullptr)
                continue;
            const auto& sp = kParamUiSpecs[static_cast<size_t> (i)];
            if (! knobs[static_cast<size_t> (i)]->isDragging())
                knobs[static_cast<size_t> (i)]->setValue (static_cast<double> (readEffectParam (*e, sp.paramId, static_cast<float> (sp.defaultVal))), false);
        }

        refreshReadouts();
        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->refreshFromEffect (e);

        linkedGrReadout->syncAccessibility();
        linkedGrReadout->repaint();
        updatePresetIndicator (liveParams);
        repaint();
    }

    void MrMuCompView::setReducedMotionOverride (std::optional<bool> enabled)
    {
        reducedMotionOverride = enabled;
    }

    bool MrMuCompView::isReducedMotionActive() const noexcept
    {
        if (reducedMotionOverride.has_value())
            return *reducedMotionOverride;
        return setup::reducedMotionEnabled();
    }

    void MrMuCompView::resetMeterHistory()
    {
        historyRing.fill ({});
        historyWritePos = 0;
        historyCount = 0;
        lastSampleTimeSec = 0.0;
        currentHistorySpanDb = 8;
        lastRawGrDb = 0.0f;
        reductionDb = 0.0f;
    }

    void MrMuCompView::pushHistorySample (double timeSec, float rawWetDb, float meterDb)
    {
        historyRing[historyWritePos] = { timeSec,
                                         std::clamp (rawWetDb, -30.0f, 0.0f),
                                         std::clamp (meterDb, -20.0f, 0.0f),
                                         true };
        historyWritePos = (historyWritePos + 1) % kHistoryCapacity;
        if (historyCount < kHistoryCapacity)
            ++historyCount;
        lastSampleTimeSec = timeSec;
        recomputeHistorySpan (timeSec);
    }

    void MrMuCompView::recomputeHistorySpan (double nowSec) noexcept
    {
        float maxAbs = 0.0f;
        if (previewActive && ! previewHistory.empty())
        {
            for (const auto& s : previewHistory)
                if (s.valid && (nowSec - s.timeSec) <= 6.05 && (nowSec - s.timeSec) >= -0.05)
                    maxAbs = std::max (maxAbs, std::max (-s.rawWetDb, -s.meterDb));
        }
        else
        {
            for (size_t i = 0; i < historyCount; ++i)
            {
                const size_t idx = (historyWritePos + kHistoryCapacity - historyCount + i) % kHistoryCapacity;
                const auto& s = historyRing[idx];
                if (s.valid && (nowSec - s.timeSec) <= 6.05 && (nowSec - s.timeSec) >= -0.05)
                    maxAbs = std::max (maxAbs, std::max (-s.rawWetDb, -s.meterDb));
            }
        }
        currentHistorySpanDb = chooseHistorySpanDb (maxAbs);
    }

    void MrMuCompView::stepMeterTickForTest (float simulatedRawGrDb, double timestampSec)
    {
        const float safeRaw = (std::isfinite (simulatedRawGrDb) && ! bypassed)
            ? std::clamp (simulatedRawGrDb, -30.0f, 0.0f)
            : 0.0f;
        lastRawGrDb = safeRaw;
        reductionDb = smoothMeterStep (reductionDb, safeRaw, ! bypassed);
        pushHistorySample (timestampSec, safeRaw, reductionDb);
        linkedGrReadout->syncAccessibility();
        linkedGrReadout->repaint();
        repaint (cachedMeterDirtyRect.isEmpty() ? getLocalBounds() : cachedMeterDirtyRect);
    }

    void MrMuCompView::setPreviewTelemetryForTest (float rawGrDb, float smoothedGrDb)
    {
        previewActive = true;
        previewRawGrDb = std::clamp (rawGrDb, -30.0f, 0.0f);
        previewMeterGrDb = std::clamp (smoothedGrDb, -20.0f, 0.0f);
        lastRawGrDb = bypassed ? 0.0f : previewRawGrDb;
        reductionDb = bypassed ? 0.0f : previewMeterGrDb;
        linkedGrReadout->syncAccessibility();
        linkedGrReadout->repaint();
        repaint (cachedMeterDirtyRect.isEmpty() ? getLocalBounds() : cachedMeterDirtyRect);
    }

    void MrMuCompView::setPreviewHistoryForTest (const std::vector<HistorySample>& samples, double nowSec)
    {
        previewActive = true;
        previewHistory = samples;
        previewNowSec = nowSec;
        recomputeHistorySpan (nowSec);
        repaint (cachedMeterDirtyRect.isEmpty() ? getLocalBounds() : cachedMeterDirtyRect);
    }

    void MrMuCompView::clearPreviewTelemetryForTest()
    {
        previewActive = false;
        previewHistory.clear();
        recomputeHistorySpan (lastSampleTimeSec);
        linkedGrReadout->syncAccessibility();
        linkedGrReadout->repaint();
        repaint();
    }

    void MrMuCompView::timerCallback()
    {
        // Stop hidden refreshes when hosted in a real OS window peer
        if (getPeer() != nullptr && ! isShowing())
            return;

        if (previewActive)
            return;

        bool anyParamMoved = false;
        if (const int ch = channel(); ch >= 0)
        {
            for (int i = 0; i < 8; ++i)
            {
                const char* pid = kParamUiSpecs[static_cast<size_t> (i)].paramId;
                if (i == kExtScIdx)
                {
                    if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, pid))
                    {
                        const bool nextExt = *v >= 0.5f;
                        if (nextExt != extScOn)
                        {
                            extScOn = nextExt;
                            extScToggle->setState (extScOn);
                            anyParamMoved = true;
                        }
                    }
                    continue;
                }
                auto* k = knobs[static_cast<size_t> (i)].get();
                if (k == nullptr || k->isDragging())
                    continue;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, pid))
                {
                    if (std::abs (k->getValue() - static_cast<double> (*v)) > 1.0e-4)
                    {
                        k->setValue (static_cast<double> (*v), false);
                        anyParamMoved = true;
                    }
                }
            }
            if (anyParamMoved)
            {
                refreshReadouts();
                if (controlsDrawer != nullptr && controlsDrawer->isVisible())
                    controlsDrawer->syncAutomatedValues (studio, ch, effectId);
            }
        }

        // Reduced motion throttles live meter cadence to ~4 Hz (every 7th tick)
        const bool reduced = isReducedMotionActive();
        if (reduced)
        {
            ++reducedMotionTickAccum;
            if (reducedMotionTickAccum < 7)
            {
                if (anyParamMoved)
                    repaint();
                return;
            }
            reducedMotionTickAccum = 0;
        }

        const auto* fx = studio.player().builtInEffect (effectId);
        if (fx != lastObservedFxPtr)
        {
            lastObservedFxPtr = fx;
            resetMeterHistory();
        }

        float rawGr = 0.0f;
        if (! bypassed && fx != nullptr)
        {
            const float reported = fx->gainReductionDb();
            if (std::isfinite (reported))
                rawGr = std::clamp (reported, -30.0f, 0.0f);
        }

        const float prevDisp = reductionDb;
        const float prevRaw  = lastRawGrDb;
        const int prevSpan   = currentHistorySpanDb;

        lastRawGrDb = rawGr;
        reductionDb = smoothMeterStep (reductionDb, rawGr, ! bypassed);

        const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const bool hasActivity = (std::fabs (rawGr) > 0.005f) || (std::fabs (reductionDb) > 0.005f)
                              || (std::fabs (prevDisp) > 0.005f) || (historyCount > 0 && modernView);
        if (hasActivity)
            pushHistorySample (nowSec, rawGr, reductionDb);

        const bool meterChanged = (std::fabs (reductionDb - prevDisp) > 0.008f)
                               || (std::fabs (lastRawGrDb - prevRaw) > 0.02f)
                               || (currentHistorySpanDb != prevSpan)
                               || (modernView && hasActivity);

        if (anyParamMoved)
        {
            linkedGrReadout->syncAccessibility();
            repaint();
        }
        else if (meterChanged)
        {
            linkedGrReadout->syncAccessibility();
            linkedGrReadout->repaint();
            repaint (cachedMeterDirtyRect.isEmpty() ? getLocalBounds() : cachedMeterDirtyRect);
        }
    }

    // -----------------------------------------------------------------------------------------
    // Layout, Input & Lifecycle Overrides
    // -----------------------------------------------------------------------------------------
    void MrMuCompView::lookAndFeelChanged()
    {
        invalidateStaticCaches();
        repaint();
    }

    void MrMuCompView::visibilityChanged()
    {
        if (isVisible())
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else if (getPeer() != nullptr)
        {
            stopTimer();
        }
    }

    void MrMuCompView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            showScaleMenu (e.getScreenPosition());
    }

    bool MrMuCompView::keyPressed (const juce::KeyPress& k)
    {
        if (k == juce::KeyPress::escapeKey && isControlsDrawerOpen())
        {
            setControlsDrawerOpen (false);
            return true;
        }
        return false;
    }

    void MrMuCompView::resized()
    {
        const auto f = computeFrame();
        invalidateStaticCaches();

        // Header controls (exact 960x480 design rects)
        prevPresetButton->setBounds    (f.rect (262.0f, 16.0f,  38.0f, 38.0f));
        presetMenuButton->setBounds    (f.rect (300.0f, 16.0f, 246.0f, 38.0f));
        nextPresetButton->setBounds    (f.rect (546.0f, 16.0f,  38.0f, 38.0f));
        restorePresetButton->setBounds (f.rect (592.0f, 16.0f,  38.0f, 38.0f));
        slotAButton->setBounds         (f.rect (655.0f, 19.0f,  37.0f, 32.0f));
        slotBButton->setBounds         (f.rect (691.0f, 19.0f,  37.0f, 32.0f));
        abCopyButton->setBounds        (f.rect (738.0f, 16.0f,  72.0f, 38.0f));
        activeSwitch->setBounds        (f.rect (824.0f, 15.0f, 122.0f, 40.0f));

        // Blue rack faceplate controls
        ioToggle->setBounds          (f.rect ( 42.0f, 101.0f,  75.0f, 149.0f));
        classicModeButton->setBounds (f.rect (705.0f,  98.0f, 104.0f,  36.0f));
        modernModeButton->setBounds  (f.rect (809.0f,  98.0f, 104.0f,  36.0f));
        linkedGrReadout->setBounds   (f.rect (705.0f, 144.0f, 208.0f,  79.0f));

        // Dirty rect for live meter ticks (instrument glass + Linked GR box)
        cachedMeterDirtyRect = f.rect (142.0f, 92.0f, 540.0f, 158.0f).getUnion (linkedGrReadout->getBounds());

        // Lower 8-column controls (centres at x = 70.5 + 117*j, y = 350; readouts at y = 409)
        for (int col = 0; col < 8; ++col)
        {
            const int pIdx = kVisualOrder[static_cast<size_t> (col)];
            const float cx = columnCentreX (col);
            if (pIdx == kExtScIdx)
            {
                extScToggle->setBounds (f.rect (cx - 47.0f, 305.0f, 94.0f, 120.0f));
                continue;
            }
            const float r = (pIdx == kTimeConstantIdx) ? 29.0f : 32.0f;
            const float hitR = r + 7.0f;
            knobs[static_cast<size_t> (pIdx)]->setBounds (f.rect (cx - hitR, 350.0f - hitR, hitR * 2.0f, hitR * 2.0f));
            readouts[static_cast<size_t> (pIdx)]->setBounds (f.rect (cx - 51.5f, 397.0f, 103.0f, 24.0f));
        }

        // Footer controls
        controlsButton->setBounds (f.rect ( 12.0f, 443.0f, 129.0f, 30.0f));
        initButton->setBounds     (f.rect (157.0f, 443.0f,  45.0f, 30.0f));
        saveButton->setBounds     (f.rect (207.0f, 443.0f,  76.0f, 30.0f));
        deleteButton->setBounds   (f.rect (287.0f, 443.0f,  70.0f, 30.0f));
        helpButton->setBounds     (f.rect (464.0f, 443.0f,  71.0f, 30.0f));
        keyButton->setBounds      (f.rect (543.0f, 443.0f, 160.0f, 30.0f));
        zoomButton->setBounds     (f.rect (797.0f, 443.0f, 102.0f, 30.0f));
        resizeHandle->setBounds   (f.rect (914.0f, 443.0f,  34.0f, 32.0f));

        zoomButton->setLabel (juce::String (juce::roundToInt (f.s * 100.0f)) + "%");
        refreshReadouts();

        if (controlsDrawer != nullptr)
        {
            const int dw = std::min (getWidth() - 16, std::max (280, juce::roundToInt (430.0f * f.u)));
            const int dh = std::min (getHeight() - 24, std::max (140, juce::roundToInt (320.0f * f.u)));
            const int dx = juce::roundToInt (f.px (12.0f));
            const int dy = std::max (8, juce::roundToInt (f.py (436.0f)) - dh - 4);
            controlsDrawer->setBounds (dx, dy, dw, dh);
        }
    }

    // -----------------------------------------------------------------------------------------
    // Static Hardware & Meter Caching + Vector Painting
    // -----------------------------------------------------------------------------------------
    void MrMuCompView::invalidateStaticCaches() noexcept
    {
        rackStaticCache = {};
        cachedRackPxBounds = {};
    }

    void MrMuCompView::ensureRackStaticCache (const LayoutFrame& f, float displayScale) const
    {
        const auto rackRect = f.rect (12.0f, 77.0f, 936.0f, 191.0f);
        const float safeScale = std::clamp (displayScale, 1.0f, 4.0f);
        const auto& lk = currentLook();

        if (rackStaticCache.isValid()
            && cachedRackPxBounds == rackRect
            && std::abs (cachedRackDisplayScale - safeScale) < 0.01f
            && cachedRackLookId == lk.id
            && cachedRackBypassed == bypassed
            && cachedRackModern == modernView
            && cachedRackSmall == f.small)
        {
            return;
        }

        const int imgW = std::max (1, juce::roundToInt (static_cast<float> (rackRect.getWidth()) * safeScale));
        const int imgH = std::max (1, juce::roundToInt (static_cast<float> (rackRect.getHeight()) * safeScale));
        rackStaticCache = juce::Image (juce::Image::ARGB, imgW, imgH, true);

        juce::Graphics cg (rackStaticCache);
        cg.addTransform (juce::AffineTransform::scale (safeScale));
        paintRackStatic (cg, f.ox - static_cast<float> (rackRect.getX()),
                             f.oy - static_cast<float> (rackRect.getY()),
                             f.u);

        cachedRackPxBounds = rackRect;
        cachedRackDisplayScale = safeScale;
        cachedRackLookId = lk.id;
        cachedRackBypassed = bypassed;
        cachedRackModern = modernView;
        cachedRackSmall = f.small;
        ++rackCacheRebuilds;
    }

    void MrMuCompView::paintHeader (juce::Graphics& g, const LayoutFrame& f) const
    {
        const float u = f.u;
        const float radOuter = std::clamp (15.0f * u, 6.0f, 24.0f);

        // Outer chassis frame
        const auto chassis = f.rectF (1.0f, 1.0f, 958.0f, 478.0f);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (chassis, radOuter);

        // Header surface (y = 2..68)
        const auto hdrTop = f.rectF (2.0f, 2.0f, 956.0f, 66.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (hdrTop, std::clamp (14.0f * u, 5.0f, 22.0f));
        g.fillRect (f.rectF (2.0f, 49.0f, 956.0f, 19.0f));

        // Bottom header hairline
        g.setColour (hairlineCol());
        g.drawLine (f.px (3.0f), f.py (68.0f), f.px (957.0f), f.py (68.0f), std::max (0.8f, 1.0f * u));

        // Gauge identity badge (16, 15, 40, 40, rx=10)
        const auto badge = f.rectF (16.0f, 15.0f, 40.0f, 40.0f);
        const float badgeRad = std::clamp (10.0f * u, 4.0f, 16.0f);
        g.setColour (colour::raised.interpolatedWith (colour::accent, 0.09f));
        g.fillRoundedRectangle (badge, badgeRad);
        g.setColour (colour::raised.interpolatedWith (colour::accent, 0.29f));
        g.drawRoundedRectangle (badge, badgeRad, std::max (0.8f, 1.0f * u));
        const float gaugeSz = std::clamp (25.0f * u, 13.0f, 40.0f);
        tabler::draw (g, tabler::Icon::gauge, badge.withSizeKeepingCentre (gaugeSz, gaugeSz), colour::accent, 1.8f);

        // Title & Subtitle
        g.setColour (colour::text);
        const float titleFs = std::clamp ((f.small ? 22.0f : 18.0f) * u, 10.5f, 32.0f);
        g.setFont (font (titleFs, Weight::semibold));
        if (f.small)
        {
            g.drawFittedText ("Mr MUComp", f.rect (67.0f, 14.0f, 185.0f, 42.0f),
                              juce::Justification::centredLeft, 1, 0.80f);
        }
        else
        {
            g.drawFittedText ("Mr MUComp", f.rect (67.0f, 14.0f, 185.0f, 24.0f),
                              juce::Justification::centredLeft, 1, 0.85f);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.55f * u, 7.8f, 18.0f), Weight::medium));
            g.drawFittedText ("Vari-Mu tube compressor", f.rect (67.0f, 39.0f, 185.0f, 16.0f),
                              juce::Justification::centredLeft, 1, 0.85f);
        }

        // Unified Preset Capsule frame (262, 16, 322, 38, rx=8) + interior vertical dividers
        const auto presetCap = f.rectF (262.0f, 16.0f, 322.0f, 38.0f);
        const float capRad = std::clamp (8.0f * u, 3.0f, 12.0f);
        g.setColour (colour::control);
        g.fillRoundedRectangle (presetCap, capRad);
        g.setColour (strokeCol());
        g.drawRoundedRectangle (presetCap, capRad, std::max (0.8f, 1.0f * u));
        g.setColour (hairlineCol());
        g.drawLine (f.px (300.0f), f.py (22.0f), f.px (300.0f), f.py (48.0f), std::max (0.8f, 1.0f * u));
        g.drawLine (f.px (546.0f), f.py (22.0f), f.px (546.0f), f.py (48.0f), std::max (0.8f, 1.0f * u));

        // Vertical dividers between header groups
        g.drawLine (f.px (641.0f), f.py (19.0f), f.px (641.0f), f.py (51.0f), std::max (0.8f, 1.0f * u));
        g.drawLine (f.px (821.0f), f.py (19.0f), f.px (821.0f), f.py (51.0f), std::max (0.8f, 1.0f * u));

        // A/B container capsule (652, 16, 79, 38, rx=8)
        const auto abCap = f.rectF (652.0f, 16.0f, 79.0f, 38.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (abCap, capRad);
        g.setColour (strokeCol());
        g.drawRoundedRectangle (abCap, capRad, std::max (0.8f, 1.0f * u));
    }

    void MrMuCompView::paintRackStatic (juce::Graphics& g, float ox, float oy, float u) const
    {
        auto rectF = [&] (float x, float y, float w, float h) -> juce::Rectangle<float>
        {
            return { ox + x * u, oy + y * u, w * u, h * u };
        };
        auto px = [&] (float x) { return ox + x * u; };
        auto py = [&] (float y) { return oy + y * u; };

        const bool small = currentScale() < 0.85f;
        const auto rackMid = rackBaseColour (bypassed);
        const auto rackTop = rackMid.interpolatedWith (pureLight(), 0.14f);
        const auto rackBot = rackMid.interpolatedWith (pureDark(), 0.38f);
        const auto rackStroke = rackMid.interpolatedWith (colour::text, 0.24f);

        // Blue enamel rack plate (12, 77, 936, 191, rx=10)
        const auto plate = rectF (12.0f, 77.0f, 936.0f, 191.0f);
        const float plateRad = std::clamp (10.0f * u, 4.0f, 16.0f);
        juce::ColourGradient rackGrad (rackTop, plate.getX(), plate.getY(),
                                       rackBot, plate.getX(), plate.getBottom(), false);
        rackGrad.addColour (0.5, rackMid);
        g.setGradientFill (rackGrad);
        g.fillRoundedRectangle (plate, plateRad);
        g.setColour (rackStroke);
        g.drawRoundedRectangle (plate.reduced (0.5f), plateRad, std::max (1.0f, 1.4f * u));

        // Top sheen & bottom shadow bevel lines
        g.setColour (pureLight().withAlpha (0.14f));
        g.drawLine (px (24.0f), py (79.0f), px (936.0f), py (79.0f), std::max (0.8f, 1.0f * u));
        g.setColour (pureDark().withAlpha (0.40f));
        g.drawLine (px (24.0f), py (266.0f), px (936.0f), py (266.0f), std::max (1.0f, 1.6f * u));

        // 4 corner slotted steel screws
        drawHardwareScrew (g, px ( 29.0f), py ( 94.0f), u);
        drawHardwareScrew (g, px (931.0f), py ( 94.0f), u);
        drawHardwareScrew (g, px ( 29.0f), py (252.0f), u);
        drawHardwareScrew (g, px (931.0f), py (252.0f), u);

        // Mode selector pill container frame (705, 98, 208, 36, rx=8)
        const auto modeBox = rectF (705.0f, 98.0f, 208.0f, 36.0f);
        g.setColour (rackMid.interpolatedWith (pureDark(), 0.68f));
        g.fillRoundedRectangle (modeBox, std::clamp (8.0f * u, 3.0f, 12.0f));
        g.setColour (rackMid.interpolatedWith (pureLight(), 0.36f));
        g.drawRoundedRectangle (modeBox, std::clamp (8.0f * u, 3.0f, 12.0f), std::max (0.8f, 0.85f * u));

        // Subtitle below Linked GR box: Stereo linked / 0 smp
        g.setColour (pureLight().interpolatedWith (colour::solo, 0.12f));
        g.setFont (font (std::clamp ((small ? 16.0f : 13.4f) * u, 8.0f, 20.0f), Weight::medium));
        const juce::String linkSub = small
            ? juce::String ("Stereo linked")
            : ("Stereo linked  " + utf8Middot() + "  0 smp");
        g.drawFittedText (linkSub, rectF (705.0f, 232.0f, 208.0f, 22.0f).toNearestInt(),
                          juce::Justification::centred, 1, 0.82f);

        // Instrument Bezel Housing (137, 87, 550, 168, rx=10)
        const float bezRad = std::clamp (10.0f * u, 4.0f, 16.0f);
        g.setColour (pureDark().withAlpha (0.58f));
        g.fillRoundedRectangle (rectF (137.0f, 90.0f, 550.0f, 168.0f), bezRad);

        const auto rimRect = rectF (137.0f, 87.0f, 550.0f, 168.0f);
        juce::ColourGradient rimGrad (hardwareKnobTop().brighter (0.08f), rimRect.getX(), rimRect.getY(),
                                      hardwareKnobTop().darker (0.28f), rimRect.getX(), rimRect.getBottom(), false);
        rimGrad.addColour (0.33, hardwareKnobMid().darker (0.25f));
        rimGrad.addColour (0.67, hardwareKnobBot());
        g.setGradientFill (rimGrad);
        g.fillRoundedRectangle (rimRect, bezRad);
        g.setColour (pureDark());
        g.drawRoundedRectangle (rimRect, bezRad, std::max (1.0f, 1.7f * u));

        const auto innerFrame = rectF (142.0f, 92.0f, 540.0f, 158.0f);
        g.setColour (hardwareKnobBot());
        g.fillRoundedRectangle (innerFrame, std::clamp (7.0f * u, 3.0f, 12.0f));
        g.setColour (hardwareSteelMid().withAlpha (0.75f));
        g.drawRoundedRectangle (innerFrame, std::clamp (7.0f * u, 3.0f, 12.0f), std::max (0.7f, 0.8f * u));

        const auto win = rectF (146.0f, 96.0f, 532.0f, 150.0f);
        const float winRad = std::clamp (5.0f * u, 2.5f, 9.0f);

        if (! modernView)
        {
            // Classic warm backlit dial face
            const auto lightTop = bypassed
                ? colour::pianoWhite.interpolatedWith (colour::warning, 0.04f)
                : pureLight().interpolatedWith (colour::warning, 0.04f);
            const auto lightMid = bypassed
                ? colour::pianoWhite.darker (0.14f)
                : pureLight().interpolatedWith (colour::warning, 0.24f);
            const auto lightEdge = bypassed
                ? colour::pianoWhite.darker (0.36f)
                : pureLight().interpolatedWith (colour::warning, 0.56f).darker (0.08f);

            juce::ColourGradient dialGrad (lightTop,
                                           win.getX() + win.getWidth() * 0.48f,
                                           win.getY() + win.getHeight() * 0.28f,
                                           lightEdge,
                                           win.getRight(), win.getBottom(), true);
            dialGrad.addColour (0.5, lightMid);
            g.setGradientFill (dialGrad);
            g.fillRoundedRectangle (win, winRad);

            // Upper glass reflection highlight (149, 99, 526, 57)
            const auto glare = rectF (149.0f, 99.0f, 526.0f, 57.0f);
            juce::ColourGradient glassGrad (pureLight().withAlpha (0.28f), glare.getX(), glare.getY(),
                                            pureLight().withAlpha (0.0f), glare.getX(), glare.getBottom(), false);
            g.setGradientFill (glassGrad);
            g.fillRoundedRectangle (glare, std::clamp (4.0f * u, 2.0f, 7.0f));

            const auto vuInk = pureDark().interpolatedWith (colour::warning, 0.14f);
            const auto vuZone = colour::danger.darker (0.28f).withSaturation (0.78f);
            const auto vuSub = vuInk.withAlpha (0.58f);

            auto strokeEllipticalArc = [&] (float rMul, float lo, float hi, juce::Colour col, float w)
            {
                juce::Path p;
                constexpr int segs = 84;
                for (int j = 0; j <= segs; ++j)
                {
                    const float n = lo + (hi - lo) * static_cast<float> (j) / static_cast<float> (segs);
                    const auto pt = meterEllipticalPoint (ox, oy, u, n, rMul);
                    if (j == 0) p.startNewSubPath (pt);
                    else        p.lineTo (pt);
                }
                g.setColour (col);
                g.strokePath (p, juce::PathStrokeType (std::max (0.8f, w * u),
                                                       juce::PathStrokeType::curved,
                                                       juce::PathStrokeType::rounded));
            };

            strokeEllipticalArc (1.0f, 0.0f, 0.27f, vuZone, 3.6f);
            strokeEllipticalArc (1.0f, 0.27f, 1.0f, vuInk, 1.8f);
            strokeEllipticalArc (0.947f, 0.0f, 1.0f, vuSub, 1.0f);

            struct Mark { int db; float norm; };
            constexpr std::array<Mark, 9> marks {{
                { -20, 0.00f }, { -15, 0.12f }, { -10, 0.27f },
                {  -7, 0.41f }, {  -5, 0.54f }, {  -3, 0.68f },
                {  -2, 0.78f }, {  -1, 0.89f }, {   0, 1.00f }
            }};

            const float numFs = std::clamp ((small ? 18.0f : 16.0f) * u, 8.2f, 28.0f);
            g.setFont (monoFont (numFs));

            for (size_t k = 0; k < marks.size(); ++k)
            {
                const float frac = marks[k].norm;
                const auto col = (frac < 0.27f) ? vuZone : vuInk;
                if (k > 0)
                {
                    for (int j = 1; j < 4; ++j)
                    {
                        const float z = marks[k - 1].norm + (frac - marks[k - 1].norm) * (static_cast<float> (j) / 4.0f);
                        const auto p1 = meterEllipticalPoint (ox, oy, u, z, 1.012f);
                        const auto p2 = meterEllipticalPoint (ox, oy, u, z, 1.055f);
                        g.setColour (z < 0.27f ? vuZone : vuInk);
                        g.drawLine (p1.x, p1.y, p2.x, p2.y, std::max (0.8f, 1.35f * u));
                    }
                }
                const auto p1 = meterEllipticalPoint (ox, oy, u, frac, 1.0f);
                const auto p2 = meterEllipticalPoint (ox, oy, u, frac, 1.103f);
                g.setColour (col);
                g.drawLine (p1.x, p1.y, p2.x, p2.y, std::max (1.1f, 2.1f * u));

                const auto lp = meterEllipticalPoint (ox, oy, u, frac, 1.214f);
                g.setColour (col);
                g.drawFittedText (juce::String (std::abs (marks[k].db)),
                                  juce::Rectangle<float> (lp.x - 16.0f * u, lp.y - 10.0f * u, 32.0f * u, 20.0f * u).toNearestInt(),
                                  juce::Justification::centred, 1, 0.85f);
            }

            // Center dial captions: GAIN REDUCTION / dB
            g.setColour (vuInk.withAlpha (0.78f));
            g.setFont (font (std::clamp ((small ? 16.0f : 14.0f) * u, 8.0f, 22.0f), Weight::semibold)
                           .withExtraKerningFactor (0.14f));
            g.drawFittedText ("GAIN REDUCTION", rectF (260.0f, 177.0f, 304.0f, 20.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.82f);

            g.setColour (vuInk.withAlpha (0.68f));
            g.setFont (font (std::clamp ((small ? 16.0f : 14.0f) * u, 8.0f, 22.0f), Weight::semibold));
            g.drawFittedText ("dB", rectF (360.0f, 198.0f, 104.0f, 18.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.85f);
        }
        else
        {
            // Modern dark scope background & static legend + grid lines
            const auto bg = scopeBgColour();
            g.setColour (bg);
            g.fillRoundedRectangle (win, winRad);

            const auto redCol = scopeRedColour();
            const auto blueCol = scopeBlueColour();
            const auto gridMajor = bg.interpolatedWith (pureLight(), 0.34f);
            const auto gridMinor = bg.interpolatedWith (pureLight(), 0.14f);
            const auto axisTxt = pureLight().interpolatedWith (colour::solo, 0.12f).withAlpha (0.86f);

            // Top legend
            g.setColour (redCol);
            g.drawLine (px (162.0f), py (112.0f), px (178.0f), py (112.0f), std::max (1.4f, 2.6f * u));
            g.setColour (redCol.interpolatedWith (pureLight(), 0.38f));
            g.setFont (font (std::clamp ((small ? 15.0f : 13.5f) * u, 7.8f, 20.0f), Weight::semibold));
            g.drawText (small ? "GR" : "Wet GR", rectF (185.0f, 102.0f, 80.0f, 20.0f).toNearestInt(),
                        juce::Justification::centredLeft, false);

            g.setColour (blueCol);
            g.drawLine (px (274.0f), py (112.0f), px (290.0f), py (112.0f), std::max (1.3f, 2.3f * u));
            g.setColour (blueCol.interpolatedWith (pureLight(), 0.34f));
            g.drawText ("Needle", rectF (298.0f, 102.0f, 90.0f, 20.0f).toNearestInt(),
                        juce::Justification::centredLeft, false);

            g.setColour (axisTxt);
            g.setFont (monoFont (std::clamp ((small ? 15.0f : 13.0f) * u, 7.8f, 20.0f)));
            g.drawText ("6 s / dB", rectF (540.0f, 102.0f, 113.0f, 20.0f).toNearestInt(),
                        juce::Justification::centredRight, false);

            // Horizontal grid lines (5 rows: y = 126 + 24*i)
            for (int i = 0; i <= 4; ++i)
            {
                const float y = py (126.0f + 24.0f * static_cast<float> (i));
                g.setColour (i == 0 ? gridMajor : gridMinor);
                g.drawLine (px (189.0f), y, px (649.0f), y, std::max (0.7f, 1.0f * u));
            }

            // Vertical grid lines & time axis labels (-6s .. Now)
            g.setFont (font (std::clamp ((small ? 14.0f : 12.5f) * u, 7.2f, 18.0f), Weight::medium));
            for (int j = 0; j <= 6; ++j)
            {
                const float x = px (189.0f + 460.0f * static_cast<float> (j) / 6.0f);
                g.setColour (gridMinor);
                g.drawLine (x, py (126.0f), x, py (222.0f), std::max (0.7f, 1.0f * u));

                const juce::String tLbl = (j == 6) ? "Now" : (juce::String (j - 6) + "s");
                g.setColour (axisTxt);
                const auto align = (j == 6) ? juce::Justification::centredRight
                                            : (j == 0 ? juce::Justification::centredLeft : juce::Justification::centred);
                const float bx = (j == 6) ? (x - 42.0f * u) : (j == 0 ? x : (x - 24.0f * u));
                g.drawText (tLbl, juce::Rectangle<float> (bx, py (225.0f), 44.0f * u, 18.0f * u).toNearestInt(),
                            align, false);
            }
        }

        // Crisp inner window border
        g.setColour (pureDark());
        g.drawRoundedRectangle (win, winRad, std::max (1.2f, 2.3f * u));
    }

    void MrMuCompView::paintClassicNeedle (juce::Graphics& g, const LayoutFrame& f) const
    {
        const float u = f.u;
        const auto clipWin = f.rectF (148.0f, 98.0f, 528.0f, 147.0f);
        juce::Path clipPath;
        clipPath.addRoundedRectangle (clipWin, std::clamp (4.0f * u, 2.0f, 7.0f));

        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (clipPath);

        const float displayGr = bypassed ? 0.0f : reductionDb;
        const auto tip = meterEllipticalPoint (f.ox, f.oy, u, grDbToVuNorm (displayGr), 1.105f);

        juce::Path needle;
        needle.startNewSubPath (f.px (409.0f), f.py (252.0f));
        needle.lineTo          (tip.x, tip.y);
        needle.lineTo          (f.px (415.0f), f.py (252.0f));
        needle.closeSubPath();

        // Soft cast shadow (+2, +3 design units)
        const auto shXf = juce::AffineTransform::translation (2.0f * u, 3.0f * u);
        g.setColour (pureDark().withAlpha (0.25f));
        g.fillPath (needle, shXf);
        g.strokePath (needle, juce::PathStrokeType (std::max (1.0f, 2.0f * u)), shXf);

        // Dark pointer needle
        g.setColour (pureDark().interpolatedWith (colour::warning, 0.06f));
        g.fillPath (needle);
        g.strokePath (needle, juce::PathStrokeType (std::max (0.8f, 1.2f * u)));

        // Bottom circular pivot hub cap (412, 248)
        const float cx = f.px (412.0f);
        const float cy = f.py (248.0f);
        const float r1 = 18.0f * u;
        g.setColour (hardwareKnobMid());
        g.fillEllipse (cx - r1, cy - r1, r1 * 2.0f, r1 * 2.0f);
        g.setColour (pureDark());
        g.drawEllipse (cx - r1, cy - r1, r1 * 2.0f, r1 * 2.0f, std::max (0.9f, 1.3f * u));

        const float r2 = 12.0f * u;
        juce::ColourGradient hubGrad (hardwareSteelLight(), cx, cy - r2,
                                      hardwareSteelDark(), cx, cy + r2, false);
        hubGrad.addColour (0.33, hardwareSteelMid());
        hubGrad.addColour (0.67, hardwareSteelDark());
        g.setGradientFill (hubGrad);
        g.fillEllipse (cx - r2, cy - r2, r2 * 2.0f, r2 * 2.0f);

        const float r3 = 8.0f * u;
        g.setColour (hardwareKnobBot());
        g.fillEllipse (cx - r3, cy - r3, r3 * 2.0f, r3 * 2.0f);
    }

    void MrMuCompView::paintModernTraces (juce::Graphics& g, const LayoutFrame& f) const
    {
        const float u = f.u;
        const float span = static_cast<float> (std::max (8, currentHistorySpanDb));
        const auto axisTxt = pureLight().interpolatedWith (colour::solo, 0.12f).withAlpha (0.88f);

        // Draw dynamic Y-axis numbers (0, -span/4, -span/2, -3*span/4, -span)
        g.setColour (axisTxt);
        g.setFont (monoFont (std::clamp ((f.small ? 14.5f : 12.8f) * u, 7.5f, 19.0f)));
        for (int i = 0; i <= 4; ++i)
        {
            const float y = f.py (126.0f + 24.0f * static_cast<float> (i));
            const int tickVal = -i * currentHistorySpanDb / 4;
            g.drawText (juce::String (tickVal),
                        juce::Rectangle<float> (f.px (148.0f), y - 8.0f * u, 35.0f * u, 16.0f * u).toNearestInt(),
                        juce::Justification::centredRight, false);
        }

        // Gather visible samples within [now - 6.0s, now]
        std::vector<HistorySample> pts;
        double nowSec = lastSampleTimeSec;
        if (previewActive && ! previewHistory.empty())
        {
            nowSec = previewNowSec;
            pts = previewHistory;
        }
        else if (historyCount > 0)
        {
            pts.reserve (historyCount);
            for (size_t i = 0; i < historyCount; ++i)
            {
                const size_t idx = (historyWritePos + kHistoryCapacity - historyCount + i) % kHistoryCapacity;
                const auto& s = historyRing[idx];
                if (s.valid && (nowSec - s.timeSec) <= 6.05 && (nowSec - s.timeSec) >= -0.05)
                    pts.push_back (s);
            }
        }

        const float plotLeft = f.px (189.0f);
        const float plotRight = f.px (649.0f);
        const float plotTop = f.py (126.0f);
        const float plotW = plotRight - plotLeft;
        const float plotH = 96.0f * u;

        auto mapY = [&] (float db) -> float
        {
            const float frac = std::clamp (-db / span, 0.0f, 1.0f);
            return plotTop + frac * plotH;
        };

        const auto redCol = scopeRedColour();
        const auto blueCol = scopeBlueColour();
        const float maxGapSec = isReducedMotionActive() ? 0.90f : 0.45f;

        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (f.rect (189.0f, 124.0f, 462.0f, 100.0f));

            if (! pts.empty())
            {
                juce::Path rawPath;
                juce::Path smoothPath;
                juce::Path fillPath;

                bool inSegment = false;
                double prevTime = 0.0;
                float segStartX = plotLeft;
                float lastX = plotLeft;

                auto closeFillSegment = [&] ()
                {
                    if (inSegment)
                    {
                        fillPath.lineTo (lastX, plotTop);
                        fillPath.lineTo (segStartX, plotTop);
                        fillPath.closeSubPath();
                    }
                };

                for (const auto& s : pts)
                {
                    const float age = static_cast<float> (std::clamp (nowSec - s.timeSec, 0.0, 6.0));
                    const float x = plotRight - (age / 6.0f) * plotW;
                    const float yRaw = mapY (bypassed ? 0.0f : s.rawWetDb);
                    const float ySmooth = mapY (bypassed ? 0.0f : s.meterDb);

                    const bool gap = inSegment && ((s.timeSec - prevTime) > static_cast<double> (maxGapSec));
                    if (! inSegment || gap)
                    {
                        closeFillSegment();
                        rawPath.startNewSubPath (x, yRaw);
                        smoothPath.startNewSubPath (x, ySmooth);
                        fillPath.startNewSubPath (x, yRaw);
                        segStartX = x;
                        inSegment = true;
                    }
                    else
                    {
                        rawPath.lineTo (x, yRaw);
                        smoothPath.lineTo (x, ySmooth);
                        fillPath.lineTo (x, yRaw);
                    }
                    lastX = x;
                    prevTime = s.timeSec;
                }
                closeFillSegment();

                juce::ColourGradient fillGrad (redCol.withAlpha (0.38f), plotLeft, plotTop,
                                               redCol.withAlpha (0.015f), plotLeft, plotTop + plotH, false);
                g.setGradientFill (fillGrad);
                g.fillPath (fillPath);

                g.setColour (blueCol);
                g.strokePath (smoothPath, juce::PathStrokeType (std::max (1.1f, 1.55f * u),
                                                                juce::PathStrokeType::curved,
                                                                juce::PathStrokeType::rounded));

                g.setColour (redCol);
                g.strokePath (rawPath, juce::PathStrokeType (std::max (1.3f, 2.1f * u),
                                                             juce::PathStrokeType::curved,
                                                             juce::PathStrokeType::rounded));
            }
            else if (bypassed)
            {
                // Clean flat zero reference line when bypassed
                g.setColour (blueCol.withAlpha (0.75f));
                g.drawLine (plotLeft, plotTop, plotRight, plotTop, std::max (1.0f, 1.4f * u));
                g.setColour (redCol.withAlpha (0.75f));
                g.drawLine (plotLeft, plotTop, plotRight, plotTop, std::max (1.2f, 1.9f * u));
            }
        }

        // Live right-edge cursor dot (cx = 649)
        const float cursorY = mapY (bypassed ? 0.0f : reductionDb);
        const float curR = std::max (2.0f, 3.1f * u);
        g.setColour (blueCol.interpolatedWith (pureLight(), 0.45f));
        g.fillEllipse (plotRight - curR, cursorY - curR, curR * 2.0f, curR * 2.0f);
    }

    void MrMuCompView::paintLowerDeckChrome (juce::Graphics& g, const LayoutFrame& f) const
    {
        const float u = f.u;
        const bool active = ! bypassed;
        const auto accentCol = active ? colour::accent : colour::textDim;

        // Lower control deck plate (12, 277, 936, 152, rx=10)
        const auto deck = f.rectF (12.0f, 277.0f, 936.0f, 152.0f);
        const float deckRad = std::clamp (10.0f * u, 4.0f, 16.0f);
        juce::ColourGradient deckGrad (colour::raised.interpolatedWith (colour::text, 0.048f), deck.getX(), deck.getY(),
                                       colour::raised.interpolatedWith (colour::panel, 0.60f), deck.getX(), deck.getBottom(), false);
        deckGrad.addColour (0.5, colour::raised);
        g.setGradientFill (deckGrad);
        g.fillRoundedRectangle (deck, deckRad);
        g.setColour (hairlineCol());
        g.drawRoundedRectangle (deck.reduced (0.5f), deckRad, std::max (0.8f, 1.0f * u));

        // Subtle top highlight inside deck
        g.setColour (colour::raised.interpolatedWith (colour::text, 0.08f));
        g.drawLine (f.px (24.0f), f.py (279.0f), f.px (936.0f), f.py (279.0f), std::max (0.8f, 1.0f * u));

        // Vertical group separators framing SC Filter & Ext SC (x = 480 and x = 714)
        g.setColour (strokeCol());
        g.drawLine (f.px (480.0f), f.py (289.0f), f.px (480.0f), f.py (417.0f), std::max (0.8f, 1.0f * u));
        g.drawLine (f.px (714.0f), f.py (289.0f), f.px (714.0f), f.py (417.0f), std::max (0.8f, 1.0f * u));

        // Column titles, outer tick marks, drop shadows, bipolar 12-o'clock ticks & Time Constant 1..6 numerals
        for (int col = 0; col < 8; ++col)
        {
            const int pIdx = kVisualOrder[static_cast<size_t> (col)];
            const auto& sp = kParamUiSpecs[static_cast<size_t> (pIdx)];
            const float cx = f.px (columnCentreX (col));
            const float cy = f.py (350.0f);

            // Column title centered at y=298 baseline (box y=282..304)
            const float titleFs = std::clamp ((f.small ? 17.0f : (sp.stepped ? 13.45f : 14.5f)) * u, 8.2f, 22.0f);
            g.setColour (colour::text);
            g.setFont (font (titleFs, Weight::semibold));
            g.drawFittedText (f.small ? sp.compactLabel : sp.label,
                              juce::Rectangle<float> (cx - 56.0f * u, f.py (283.0f), 112.0f * u, 21.0f * u).toNearestInt(),
                              juce::Justification::centred, 1, 0.78f);

            if (pIdx == kExtScIdx)
                continue;

            const float r = (sp.stepped ? 29.0f : 32.0f) * u;
            const int count = sp.stepped ? 5 : 20;
            const int activeStep = sp.stepped && knobs[static_cast<size_t> (pIdx)] != nullptr
                ? std::clamp (juce::roundToInt (knobs[static_cast<size_t> (pIdx)]->getValue()), 0, 5)
                : -1;

            // Soft drop shadow behind knob (cx, cy + 4, r + 5)
            const float shR = r + 5.0f * u;
            juce::ColourGradient shGrad (colour::canvas.withAlpha (0.88f), cx, cy + 4.0f * u,
                                         colour::canvas.withAlpha (0.0f), cx + shR, cy + 4.0f * u, true);
            g.setGradientFill (shGrad);
            g.fillEllipse (cx - shR, cy + 4.0f * u - shR, shR * 2.0f, shR * 2.0f);

            // Radial tick marks around knob
            for (int j = 0; j <= count; ++j)
            {
                const float deg = kDialStartDeg + kDialSweepDeg * static_cast<float> (j) / static_cast<float> (count);
                const bool major = sp.stepped || (j % 5 == 0);
                if (! major && f.small && (j % 2 != 0))
                    continue;
                const auto p1 = polarPoint (cx, cy, r + 3.0f * u, deg);
                const auto p2 = polarPoint (cx, cy, r + (major ? 7.0f : 4.0f) * u, deg);
                g.setColour (major ? colour::textDim : strokeCol());
                g.drawLine (p1.x, p1.y, p2.x, p2.y, std::max (0.8f, (major ? 1.6f : 1.1f) * u));

                if (sp.stepped)
                {
                    const auto np = polarPoint (cx, cy, r + 15.0f * u, deg);
                    const bool isCur = (j == activeStep);
                    g.setColour (isCur ? readableAccent (active) : colour::textDim);
                    g.setFont (font (std::clamp ((f.small ? 15.0f : 13.7f) * u, 8.0f, 21.0f),
                                     isCur ? Weight::semibold : Weight::medium));
                    g.drawFittedText (juce::String (j + 1),
                                      juce::Rectangle<float> (np.x - 11.0f * u, np.y - 9.0f * u, 22.0f * u, 18.0f * u).toNearestInt(),
                                      juce::Justification::centred, 1, 0.9f);
                }
            }

            // Bipolar 12 o'clock center-zero accent mark on Input & Output
            if (sp.bipolar)
            {
                const auto p1 = polarPoint (cx, cy, r + 2.0f * u, 0.0f);
                const auto p2 = polarPoint (cx, cy, r + 8.0f * u, 0.0f);
                g.setColour (accentCol);
                g.drawLine (p1.x, p1.y, p2.x, p2.y, std::max (1.2f, 2.0f * u));
            }
        }
    }

    void MrMuCompView::paintFooter (juce::Graphics& g, const LayoutFrame& f) const
    {
        const float u = f.u;

        // Top footer hairline (12..948, y=436)
        g.setColour (hairlineCol());
        g.drawLine (f.px (12.0f), f.py (436.0f), f.px (948.0f), f.py (436.0f), std::max (0.8f, 1.0f * u));

        // Vertical dividers
        g.drawLine (f.px (152.0f), f.py (449.0f), f.px (152.0f), f.py (467.0f), std::max (0.8f, 1.0f * u));
        g.drawLine (f.px (362.0f), f.py (449.0f), f.px (362.0f), f.py (467.0f), std::max (0.8f, 1.0f * u));
        g.drawLine (f.px (793.0f), f.py (449.0f), f.px (793.0f), f.py (467.0f), std::max (0.8f, 1.0f * u));

        // Host channel indicator (waveform icon + Master / Ch N)
        const float wfSz = std::clamp (16.0f * u, 9.5f, 22.0f);
        tabler::draw (g, tabler::Icon::waveform,
                      juce::Rectangle<float> (f.px (386.0f) - wfSz * 0.5f, f.py (458.0f) - wfSz * 0.5f, wfSz, wfSz),
                      colour::accent, 1.8f);
        g.setColour (colour::textDim);
        g.setFont (font (std::clamp ((f.small ? 15.0f : 12.8f) * u, 8.0f, 20.0f), Weight::medium));
        g.drawFittedText (channelContextText(), f.rect (402.0f, 444.0f, 60.0f, 28.0f),
                          juce::Justification::centredLeft, 1, 0.78f);

        // Dynamics family label (hidden when small)
        if (! f.small)
        {
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.5f * u, 8.0f, 19.0f), Weight::semibold));
            g.drawFittedText ("Dynamics", f.rect (708.0f, 444.0f, 70.0f, 28.0f),
                              juce::Justification::centredRight, 1, 0.85f);
        }

        // Outer chassis stroke (drawn last so frame stays crisp around all regions)
        const auto chassis = f.rectF (1.0f, 1.0f, 958.0f, 478.0f);
        g.setColour (strokeCol());
        g.drawRoundedRectangle (chassis, std::clamp (15.0f * u, 6.0f, 24.0f), std::max (1.0f, 1.25f * u));
    }

    void MrMuCompView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const auto f = computeFrame();

        // 1. Header chrome
        paintHeader (g, f);

        // 2. Cached blue rack faceplate + static meter bezel/scale/grid
        const float displayScale = g.getInternalContext().getPhysicalPixelScaleFactor();
        ensureRackStaticCache (f, displayScale);
        if (rackStaticCache.isValid())
        {
            const auto rackRect = f.rect (12.0f, 77.0f, 936.0f, 191.0f);
            g.drawImage (rackStaticCache, rackRect.toFloat(), juce::RectanglePlacement::stretchToFit);
        }

        // 3. Dynamic meter layer (Classic needle OR Modern 6-second traces)
        if (! modernView)
            paintClassicNeedle (g, f);
        else
            paintModernTraces (g, f);

        // 4. Lower 8-column control deck plate, dividers, shadows, ticks & Time Constant 1..6 labels
        paintLowerDeckChrome (g, f);

        // 5. Unified footer chrome & outer chassis border
        paintFooter (g, f);

        // 6. Live resize % badge while dragging corner handle
        if (draggingScale)
        {
            const auto badge = f.rectF (860.0f, 408.0f, 80.0f, 24.0f);
            g.setColour (colour::accent);
            g.fillRoundedRectangle (badge, std::clamp (5.0f * f.u, 3.0f, 8.0f));
            g.setColour (colour::onAccent);
            g.setFont (monoFont (std::clamp (13.0f * f.u, 8.5f, 19.0f)));
            g.drawFittedText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%",
                              badge.toNearestInt(), juce::Justification::centred, 1);
        }
    }
}
