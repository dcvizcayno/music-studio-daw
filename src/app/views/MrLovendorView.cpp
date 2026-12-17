#include "MrLovendorView.h"

#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ui/TablerIcons.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace ml = dsp::mrLovendor;

    namespace
    {
        constexpr float kKnobStartDeg = 221.0f; // -139 deg from 12 o'clock (278 deg sweep)
        constexpr float kKnobEndDeg   = 499.0f; // +139 deg from 12 o'clock
        constexpr float kVuMaxAngle   = 0.82f;  // radians from vertical (-20..+3 VU)

        [[nodiscard]] juce::String utf8Minus()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x92");
        }

        [[nodiscard]] juce::String utf8Infinity()
        {
            return juce::String::fromUTF8 ("\xE2\x88\x9E");
        }

        [[nodiscard]] juce::String utf8EnDash()
        {
            return juce::String::fromUTF8 ("\xE2\x80\x93");
        }

        [[nodiscard]] juce::String utf8Middots()
        {
            return juce::String::fromUTF8 ("\xC2\xB7\xC2\xB7\xC2\xB7");
        }

        [[nodiscard]] juce::Colour fieldSurface() noexcept
        {
            return colour::canvas;
        }

        [[nodiscard]] juce::Colour sectionHairline() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.19f);
        }

        [[nodiscard]] juce::Colour strokeLine() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, 0.27f);
        }

        [[nodiscard]] juce::Colour readableTint (juce::Colour c) noexcept
        {
            return c.interpolatedWith (colour::text, currentLook().dark ? 0.18f : 0.45f);
        }

        [[nodiscard]] juce::Colour mutedRoleColour() noexcept
        {
            return colour::raised.interpolatedWith (colour::textDim, 0.69f);
        }

        [[nodiscard]] juce::Colour ndDarkBacking() noexcept
        {
            return currentLook().id == "high-contrast" ? colour::canvas : colour::onContent;
        }

        [[nodiscard]] juce::Colour ndActiveRedInk() noexcept
        {
            // Keep vivid luminous red with >= 5.5:1 AA contrast against dark tokenized backing on both dark and light Looks.
            return currentLook().dark
                ? colour::record
                : colour::record.interpolatedWith (colour::pianoWhite, 0.30f);
        }

        [[nodiscard]] juce::Colour ndBypassedWhiteInk() noexcept
        {
            return currentLook().id == "high-contrast"
                ? colour::text
                : colour::pianoWhite.brighter (0.35f);
        }

        [[nodiscard]] const juce::Path& diHeaderIconPath()
        {
            static const juce::Path p = juce::Drawable::parseSVGPath ("M3 12h3l2-8 4 16 4-16 2 8h3");
            return p;
        }

        [[nodiscard]] const juce::Path& bassHeaderIconPath()
        {
            static const juce::Path p = juce::Drawable::parseSVGPath ("M2 12c3 0 3-8 6-8s3 16 6 16 3-8 8-8");
            return p;
        }

        [[nodiscard]] const juce::Path& infoCircleIconPath()
        {
            static const juce::Path p = []
            {
                juce::Path path;
                path.addEllipse (3.0f, 3.0f, 18.0f, 18.0f);
                path.startNewSubPath (12.0f, 8.8f);
                path.lineTo (12.0f, 9.2f);
                path.startNewSubPath (11.0f, 12.0f);
                path.lineTo (12.0f, 12.0f);
                path.lineTo (12.0f, 16.0f);
                path.lineTo (13.2f, 16.0f);
                return path;
            }();
            return p;
        }

        void drawVectorIcon24 (juce::Graphics& g, const juce::Path& iconPath, juce::Rectangle<float> box,
                               juce::Colour c, float strokeWidth)
        {
            const float scale = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const auto tx = box.getCentreX() - 12.0f * scale;
            const auto ty = box.getCentreY() - 12.0f * scale;
            const auto xform = juce::AffineTransform::scale (scale).translated (tx, ty);
            g.setColour (c);
            g.strokePath (iconPath,
                          juce::PathStrokeType (std::max (1.0f, strokeWidth * scale),
                                                juce::PathStrokeType::curved,
                                                juce::PathStrokeType::rounded),
                          xform);
        }

        [[nodiscard]] juce::String formatPercent (double v)
        {
            return juce::String (juce::roundToInt (std::clamp (v, 0.0, 100.0))) + "%";
        }

        [[nodiscard]] juce::String formatHz (double v)
        {
            const double clamped = std::clamp (v, 60.0, 180.0);
            const double rounded = std::round (clamped * 10.0) * 0.1;
            if (std::fabs (rounded - std::round (rounded)) < 0.05)
                return juce::String (juce::roundToInt (rounded)) + " Hz";
            return juce::String (rounded, 1) + " Hz";
        }

        [[nodiscard]] juce::String formatDb (double v, bool alwaysSign = true)
        {
            double r = std::round (v * 10.0) * 0.1;
            if (std::fabs (r) < 0.05)
                r = 0.0;
            if (r < 0.0)
                return utf8Minus() + juce::String (-r, 1) + " dB";
            const juce::String sign = (alwaysSign && r > 0.0) ? "+" : "";
            return sign + juce::String (r, 1) + " dB";
        }

        [[nodiscard]] juce::String formatPeakDb (float db)
        {
            if (! std::isfinite (db) || db <= -90.0f)
                return utf8Minus() + utf8Infinity();
            float r = std::round (db * 10.0f) * 0.1f;
            if (std::fabs (r) < 0.05f)
                r = 0.0f;
            if (r < 0.0f)
                return utf8Minus() + juce::String (-r, 1);
            return (r > 0.0f ? "+" : "") + juce::String (r, 1);
        }

        [[nodiscard]] juce::String formatVuNumeric (float vuDb, bool hasSignal)
        {
            if (! hasSignal || ! std::isfinite (vuDb) || vuDb <= -39.5f)
                return utf8Minus() + utf8Infinity() + " VU";
            float r = std::round (std::clamp (vuDb, -20.0f, 3.0f) * 10.0f) * 0.1f;
            if (std::fabs (r) < 0.05f)
                r = 0.0f;
            if (r < 0.0f)
                return utf8Minus() + juce::String (-r, 1) + " VU";
            return (r > 0.0f ? "+" : "") + juce::String (r, 1) + " VU";
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, double& outVal)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (utf8Minus(), "-");
            s = s.replace ("db", "").replace ("hz", "").replace ("%", "").replace ("+", "").trim();
            if (s.isEmpty())
                return false;
            char* endPtr = nullptr;
            const std::string utf = s.toStdString();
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

        [[nodiscard]] const char* paramIdForIndex (int idx) noexcept
        {
            switch (idx)
            {
                case ml::diPowerIndex:      return "diPower";
                case ml::diLevelIndex:      return "diLevel";
                case ml::diMixIndex:        return "diMix";
                case ml::ndPowerIndex:      return "ndPower";
                case ml::ndFrequencyIndex:  return "ndFrequency";
                case ml::ndBoostIndex:      return "ndBoost";
                case ml::ndOutputIndex:     return "ndOutput";
                case ml::masterVolumeIndex: return "masterVolume";
                default:                    return nullptr;
            }
        }

        /** Scrollable, token-styled rendering of the built-in mr-lovendor Help guide. */
        struct HelpPage final : public juce::Component
        {
            explicit HelpPage (const model::guides::Guide& g) : guide (g) { setOpaque (true); }

            int layoutFor (int width)
            {
                layouts.clear();
                const float w = static_cast<float> (std::max (200, width)) - 2.0f * pad;
                float y = pad;
                auto addBlock = [&] (const juce::String& text, const juce::Font& f, const juce::Colour& c, float gapAfter)
                {
                    juce::AttributedString a;
                    a.setWordWrap (juce::AttributedString::byWord);
                    a.append (text, f, c);
                    juce::TextLayout l;
                    l.createLayout (a, w);
                    const float blockH = l.getHeight();
                    layouts.push_back ({ std::move (l), y });
                    y += blockH + gapAfter;
                };
                addBlock (juce::String::fromUTF8 (guide.title.c_str()), font (17.0f, Weight::semibold), colour::text, 6.0f);
                addBlock (juce::String::fromUTF8 (guide.summary.c_str()), font (12.0f), colour::textDim, 14.0f);
                int n = 1;
                for (const auto& s : guide.steps)
                {
                    addBlock (juce::String (n++) + ". " + juce::String::fromUTF8 (s.title.c_str()), font (13.0f, Weight::semibold), colour::text, 3.0f);
                    addBlock (juce::String::fromUTF8 (s.body.c_str()), font (12.0f), colour::textDim, s.hint.empty() ? 14.0f : 4.0f);
                    if (! s.hint.empty())
                        addBlock (juce::String::fromUTF8 (s.hint.c_str()), font (11.0f), colour::textDim, 14.0f);
                }
                return juce::roundToInt (y + pad);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                for (const auto& b : layouts)
                    b.layout.draw (g, juce::Rectangle<float> (pad, b.y, static_cast<float> (getWidth()) - 2.0f * pad, b.layout.getHeight()));
            }

            struct Block { juce::TextLayout layout; float y; };
            static constexpr float pad = 18.0f;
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
                const int w = viewport.getMaximumVisibleWidth();
                page.setSize (w, page.layoutFor (w));
            }

            void parentHierarchyChanged() override
            {
                if (isShowing())
                    viewport.grabKeyboardFocus();
            }

            HelpPage page;
            juce::Viewport viewport;
        };

        juce::Component::SafePointer<juce::DialogWindow>& helpWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }
    }

    // =========================================================================================
    // Local v5.1 Layered Dial LookAndFeel (scoped strictly to MrLovendorView's 6 ui::Knobs)
    // =========================================================================================
    struct MrLovendorView::KnobLookAndFeel final : public juce::LookAndFeel_V4
    {
        explicit KnobLookAndFeel (MrLovendorView& o) : owner (o) {}

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                               float startAngle, float endAngle, juce::Slider& s) override
        {
            const auto bounds = juce::Rectangle<int> (x, y, w, h).toFloat();
            const float side = std::min (bounds.getWidth(), bounds.getHeight());
            const int paramIdx = static_cast<int> (s.getProperties().getWithDefault ("mvsParamIndex", ml::diLevelIndex));
            const float baseRingR = static_cast<float> (s.getProperties().getWithDefault ("mvsRingRadius", 41.0));
            const float baseHalf  = static_cast<float> (s.getProperties().getWithDefault ("mvsHalfBox", 50.0));
            const float scale     = side / std::max (1.0f, 2.0f * baseHalf);
            const auto centre     = bounds.getCentre();
            const float r         = baseRingR * scale;
            const float angle     = startAngle + pos * (endAngle - startAngle);
            const bool active     = owner.isParamEffectivelyActive (paramIdx);
            const auto roleCol    = owner.semanticColourForParam (paramIdx);
            const auto arcCol     = active ? roleCol : mutedRoleColour();
            const bool compact    = owner.currentScale() < 0.70f;

            const auto& lk = currentLook();
            const juce::Colour dialBase = colour::controlHover;
            const juce::Colour shade    = colour::canvas.darker (lk.dark ? 0.55f : 0.22f);
            const juce::Colour ringBg   = colour::raised.interpolatedWith (colour::text, 0.22f);
            const juce::Colour minorTickCol = colour::raised.interpolatedWith (colour::text, 0.34f);
            const juce::Colour majorTickCol = colour::textDim;

            // 1. Perimeter radial ticks (32 intervals at full size, 8 intervals at compact < 70%)
            const int totalTicks = compact ? 8 : 32;
            const float tickIn   = r + 4.2f * scale;
            const float tickMaj  = std::min (side * 0.5f - 1.0f, r + 8.4f * scale);
            const float tickMin  = std::min (side * 0.5f - 1.0f, r + 5.8f * scale);
            for (int k = 0; k <= totalTicks; ++k)
            {
                const bool major = compact || (k % 4 == 0);
                const float frac = static_cast<float> (k) / static_cast<float> (totalTicks);
                const float ta   = startAngle + frac * (endAngle - startAngle);
                const float rOut = major ? tickMaj : tickMin;
                g.setColour (major ? majorTickCol : minorTickCol);
                g.drawLine ({ centre.getPointOnCircumference (tickIn, ta),
                              centre.getPointOnCircumference (rOut, ta) },
                            std::max (0.75f, (major ? 1.4f : 0.95f) * scale));
            }

            // 2. 278-deg track arc + single value arc (zero-anchored for ND Output and Master Volume)
            const float trackW = std::max (1.8f, 3.6f * scale);
            const float valueW = std::max (2.0f, 4.0f * scale);
            {
                juce::Path track;
                track.addCentredArc (centre.x, centre.y, r, r, 0.0f, startAngle, endAngle, true);
                g.setColour (ringBg);
                g.strokePath (track, juce::PathStrokeType (trackW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            const bool bipolar = (s.getMinimum() < 0.0 && s.getMaximum() > 0.0);
            const float zeroProp = bipolar
                ? static_cast<float> (juce::jlimit (0.0, 1.0, s.valueToProportionOfLength (0.0)))
                : 0.0f;
            const float zeroAngle = startAngle + zeroProp * (endAngle - startAngle);

            if (std::abs (angle - zeroAngle) > 0.01f)
            {
                juce::Path valArc;
                valArc.addCentredArc (centre.x, centre.y, r, r, 0.0f,
                                      std::min (zeroAngle, angle), std::max (zeroAngle, angle), true);
                g.setColour (arcCol);
                g.strokePath (valArc, juce::PathStrokeType (valueW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Explicit 0 dB reference tick on bipolar trims (ND Output at 12 o'clock, Master Volume at 2/3)
            if (bipolar)
            {
                const float refIn  = r + 3.6f * scale;
                const float refOut = std::min (side * 0.5f - 0.8f, r + 8.8f * scale);
                g.setColour (arcCol);
                g.drawLine ({ centre.getPointOnCircumference (refIn, zeroAngle),
                              centre.getPointOnCircumference (refOut, zeroAngle) },
                            std::max (1.2f, 2.0f * scale));
            }

            // 3. Layered v5.1 dial body: drop shadow, dark bezel, alloy ring, radial dome, lathe rings
            {
                const float shR = r * 0.97f;
                const auto shCenter = centre.translated (0.0f, 3.0f * scale);
                juce::ColourGradient shGrad (shade.withAlpha (lk.dark ? 0.88f : 0.28f), shCenter.x, shCenter.y,
                                             shade.withAlpha (0.0f), shCenter.x + shR, shCenter.y, true);
                g.setGradientFill (shGrad);
                g.fillEllipse (juce::Rectangle<float> (shR * 2.0f, shR * 2.0f).withCentre (shCenter));
            }
            {
                const float outerR = r * 0.91f;
                g.setColour (shade);
                g.fillEllipse (juce::Rectangle<float> (outerR * 2.0f, outerR * 2.0f).withCentre (centre));

                const float alloyR = r * 0.87f;
                juce::ColourGradient alloyGrad (dialBase.interpolatedWith (colour::text, lk.dark ? 0.42f : 0.22f),
                                                centre.x, centre.y - alloyR,
                                                dialBase.interpolatedWith (colour::text, lk.dark ? 0.28f : 0.14f),
                                                centre.x, centre.y + alloyR, false);
                alloyGrad.addColour (0.33, dialBase.interpolatedWith (colour::text, 0.14f));
                alloyGrad.addColour (0.67, shade);
                g.setGradientFill (alloyGrad);
                g.fillEllipse (juce::Rectangle<float> (alloyR * 2.0f, alloyR * 2.0f).withCentre (centre));

                const float midR = r * 0.82f;
                g.setColour (dialBase);
                g.fillEllipse (juce::Rectangle<float> (midR * 2.0f, midR * 2.0f).withCentre (centre));

                const float faceR = r * 0.77f;
                juce::ColourGradient faceGrad (dialBase.brighter (lk.dark ? 0.18f : 0.32f),
                                               centre.x - faceR * 0.10f, centre.y - faceR * 0.42f,
                                               dialBase.interpolatedWith (shade, lk.dark ? 0.45f : 0.16f),
                                               centre.x + faceR * 0.65f, centre.y + faceR * 0.72f, true);
                faceGrad.addColour (0.50, dialBase);
                g.setGradientFill (faceGrad);
                g.fillEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre));
                g.setColour (shade.withAlpha (0.85f));
                g.drawEllipse (juce::Rectangle<float> (faceR * 2.0f, faceR * 2.0f).withCentre (centre), std::max (0.6f, 0.82f * scale));

                const float rimR = r * 0.73f;
                g.setColour (dialBase.interpolatedWith (colour::text, 0.16f));
                g.drawEllipse (juce::Rectangle<float> (rimR * 2.0f, rimR * 2.0f).withCentre (centre), std::max (0.5f, 0.85f * scale));

                if (! compact && scale >= 0.70f)
                {
                    g.setColour (dialBase.interpolatedWith (colour::text, 0.14f).withAlpha (0.40f));
                    for (int j = 0; j < 7; ++j)
                    {
                        const float rr = r * (0.22f + 0.065f * static_cast<float> (j));
                        g.drawEllipse (juce::Rectangle<float> (rr * 2.0f, rr * 2.0f).withCentre (centre), 0.30f * scale);
                    }
                }
            }

            // 4. High-contrast pointer with shadow halo + endpoint dot on value ring
            {
                const auto p0 = centre.getPointOnCircumference (r * 0.24f, angle);
                const auto p1 = centre.getPointOnCircumference (r * 0.68f, angle);
                g.setColour (shade.withAlpha (0.92f));
                g.drawLine ({ p0, p1 }, std::max (2.0f, 4.1f * scale));
                g.setColour (active ? colour::text : colour::textDim);
                g.drawLine ({ p0, p1 }, std::max (1.4f, 2.9f * scale));

                const auto dotPt = centre.getPointOnCircumference (r, angle);
                const float dotR = std::max (2.0f, 3.25f * scale);
                g.setColour (arcCol);
                g.fillEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt));
                g.setColour (fieldSurface());
                g.drawEllipse (juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (dotPt), std::max (0.7f, 1.15f * scale));
            }

            // 5. Visible keyboard focus ring
            if (s.hasKeyboardFocus (false))
            {
                const float focusR = std::min (side * 0.5f - 1.0f, r + 8.8f * scale);
                g.setColour (colour::accent);
                g.drawEllipse (juce::Rectangle<float> (focusR * 2.0f, focusR * 2.0f).withCentre (centre), std::max (1.4f, 1.8f * scale));
            }
        }

    private:
        MrLovendorView& owner;
    };

    // =========================================================================================
    // Independent DI Power Switch (label on left, warm moving-thumb pill on right)
    // =========================================================================================
    struct MrLovendorView::DiPowerSwitch final : public juce::Button
    {
        explicit DiPowerSwitch (MrLovendorView& o) : juce::Button ("DI Power"), owner (o)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
            setTitle ("DI Power");
            setDescription ("Toggle DI color branch independently. Preserves Level and Mix when bypassed.");
            setTooltip ("Bypass or enable DI color branch only (keeps ND and Level/Mix intact; Space or Enter toggles)");
        }

        void setScale (float s) noexcept { uiScale = s; }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat();
            const float s = uiScale;
            const bool on = getToggleState();
            const bool compact = s < 0.70f;
            const auto amber = owner.diRoleColour();

            const float pillH = std::clamp (22.0f * s, 12.0f, 44.0f);
            const float pillW = std::clamp (44.0f * s, 24.0f, 88.0f);
            const auto pill = juce::Rectangle<float> (r.getRight() - pillW - 2.0f * s,
                                                      r.getCentreY() - pillH * 0.5f,
                                                      pillW, pillH);
            const float rad = pillH * 0.5f;

            // Hover / focus backing highlight
            if (hasKeyboardFocus (false) || highlighted || down)
            {
                const auto hi = r.reduced (0.5f);
                g.setColour (down ? colour::controlDown.withAlpha (0.45f)
                                  : highlighted ? colour::controlHover.withAlpha (0.35f)
                                                : colour::accentSoft.withAlpha (0.20f));
                g.fillRoundedRectangle (hi, std::clamp (7.0f * s, 4.0f, 12.0f));
                if (hasKeyboardFocus (false))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (hi, std::clamp (7.0f * s, 4.0f, 12.0f), 1.6f);
                }
            }

            // Explicit status label on left ("On" / "Bypassed", compact "On" / "Off")
            const auto labelBox = juce::Rectangle<float> (r.getX() + 2.0f, r.getY(),
                                                          std::max (12.0f, pill.getX() - r.getX() - 8.0f * s),
                                                          r.getHeight());
            const juce::String statusTxt = on ? "On" : (compact ? "Off" : "Bypassed");
            g.setColour (on ? colour::text : colour::textDim);
            g.setFont (font (std::clamp ((compact ? 15.0f : 12.5f) * s, 8.0f, 22.0f), Weight::semibold));
            g.drawFittedText (statusTxt, labelBox.toNearestInt(), juce::Justification::centredRight, 1, 0.72f);

            // Pill track
            const auto trackFill = on ? amber : fieldSurface();
            g.setColour (owner.isHostBypassed() ? trackFill.withMultipliedAlpha (0.65f) : trackFill);
            g.fillRoundedRectangle (pill, rad);
            g.setColour (on ? amber : strokeLine());
            g.drawRoundedRectangle (pill.reduced (0.5f), rad, std::max (1.0f, 1.25f * s));

            // Moving thumb (left = off, right = on)
            const float thumbR = std::max (3.5f, pillH * 0.34f);
            const float thumbCx = on ? (pill.getRight() - pillH * 0.5f) : (pill.getX() + pillH * 0.5f);
            const auto thumbBox = juce::Rectangle<float> (thumbR * 2.0f, thumbR * 2.0f).withCentre ({ thumbCx, pill.getCentreY() });
            g.setColour (on ? textOnColour (amber) : colour::textDim);
            g.fillEllipse (thumbBox);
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

        MrLovendorView& owner;
        float uiScale = 1.0f;
    };

    // =========================================================================================
    // Clickable ND Toggle Button (red active + filled dot / white bypassed + open ring)
    // =========================================================================================
    struct MrLovendorView::NdToggleButton final : public juce::Button
    {
        NdToggleButton() : juce::Button ("ND")
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setClickingTogglesState (false);
            setTitle ("ND Bass Harmonics Branch");
            setDescription ("Toggle ND bass lift and harmonic branch. Red with filled dot when active, white with open ring when bypassed.");
            setTooltip ("Toggle ND branch only (red = Active, white = Bypassed; Space or Enter toggles). Bypass ND to remove the built-in +1.0 dB lift.");
        }

        void setScale (float s) noexcept { uiScale = s; }
        void setHostBypassed (bool b) noexcept { if (hostByp != b) { hostByp = b; repaint(); } }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = uiScale;
            const float rad = std::clamp (7.0f * s, 4.0f, 12.0f);
            const bool active = getToggleState();
            const bool compact = s < 0.70f;

            auto bg = ndDarkBacking();
            if (down)
                bg = bg.brighter (0.14f);
            else if (highlighted)
                bg = bg.brighter (0.08f);

            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);

            const auto ink = active ? ndActiveRedInk() : ndBypassedWhiteInk();
            const auto borderCol = hasKeyboardFocus (false)
                ? colour::accent
                : (active ? ink : strokeLine());
            g.setColour (borderCol);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 2.0f : std::max (1.0f, 1.3f * s));

            auto inner = r.reduced (std::max (5.0f, 9.0f * s), 1.5f);
            const auto drawInk = hostByp ? ink.withMultipliedAlpha (0.72f) : ink;

            // Power icon on left
            const float iconSz = std::clamp (16.0f * s, 9.0f, 28.0f);
            auto iconBox = inner.removeFromLeft (iconSz);
            tabler::draw (g, tabler::Icon::power, iconBox.withSizeKeepingCentre (iconSz, iconSz), drawInk, 1.85f);
            inner.removeFromLeft (std::max (3.5f, 7.0f * s));

            // Shape cue on right (solid dot when active, open ring when bypassed -> never color-only)
            const float dotDia = std::clamp (8.0f * s, 4.5f, 14.0f);
            auto dotBox = inner.removeFromRight (dotDia + 2.0f).withSizeKeepingCentre (dotDia, dotDia);
            if (active)
            {
                g.setColour (drawInk);
                g.fillEllipse (dotBox);
            }
            else
            {
                g.setColour (bg);
                g.fillEllipse (dotBox);
                g.setColour (drawInk);
                g.drawEllipse (dotBox, std::max (1.1f, 1.5f * s));
            }
            inner.removeFromRight (std::max (3.0f, 5.0f * s));

            // Bold "ND" + explicit state text ("Active"/"Bypassed" full, "ON"/"OFF" compact)
            const float ndFontSz = std::clamp ((compact ? 15.5f : 14.0f) * s, 8.5f, 24.0f);
            const float stFontSz = std::clamp ((compact ? 15.0f : 12.5f) * s, 8.0f, 22.0f);
            const juce::String stateTxt = active ? (compact ? "ON" : "Active") : (compact ? "OFF" : "Bypassed");

            g.setColour (drawInk);
            const auto ndFont = font (ndFontSz, Weight::semibold);
            g.setFont (ndFont);
            const float ndW = juce::GlyphArrangement::getStringWidth (ndFont, "ND") + std::max (4.0f, 7.0f * s);
            auto ndBox = inner.removeFromLeft (std::min (ndW, inner.getWidth() * 0.45f));
            g.drawText ("ND", ndBox, juce::Justification::centredLeft, false);

            g.setFont (font (stFontSz, Weight::semibold));
            g.drawFittedText (stateTxt, inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.72f);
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

        float uiScale = 1.0f;
        bool hostByp = false;
    };

    // =========================================================================================
    // Master Output Help Button (info-circle + "Help" at >= 70%, compact "?" at < 70%)
    // =========================================================================================
    struct MrLovendorView::HelpButton final : public juce::Button
    {
        HelpButton() : juce::Button ("Help")
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Mr Lovendor Help");
            setTooltip ("Open the Mr Lovendor guide (routing, controls, metering, and starting workflows)");
        }

        void setScale (float s) noexcept { uiScale = s; }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = uiScale;
            const float rad = std::clamp (7.0f * s, 4.0f, 12.0f);
            const bool compact = s < 0.70f;

            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            if (compact)
            {
                g.setColour (colour::text);
                g.setFont (font (std::clamp (17.5f * s, 9.0f, 22.0f), Weight::semibold));
                g.drawText ("?", r.toNearestInt(), juce::Justification::centred, false);
                return;
            }

            auto inner = r.reduced (std::max (4.0f, 7.0f * s), 1.0f);
            const float iconSz = std::clamp (15.0f * s, 10.0f, 26.0f);
            auto icBox = inner.removeFromLeft (iconSz);
            drawVectorIcon24 (g, infoCircleIconPath(), icBox.withSizeKeepingCentre (iconSz, iconSz), colour::textDim, 1.85f);
            inner.removeFromLeft (std::max (3.0f, 4.0f * s));
            g.setColour (colour::text);
            g.setFont (font (std::clamp (12.5f * s, 8.5f, 22.0f), Weight::semibold));
            g.drawFittedText ("Help", inner.toNearestInt(), juce::Justification::centred, 1, 0.75f);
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

        float uiScale = 1.0f;
    };

    // =========================================================================================
    // Click-to-Edit Tabular Value Readout Pill (inline TextEditor, single undo & gesture)
    // =========================================================================================
    struct MrLovendorView::ValueReadout final : public juce::Component, public juce::SettableTooltipClient
    {
        ValueReadout (MrLovendorView& o, int paramIdx, const juce::String& name)
            : owner (o), paramIndex (paramIdx)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::IBeamCursor);
            setTitle ("Edit " + name);
            setTooltip ("Click or press Enter to enter an exact value for " + name + " (Escape cancels)");
        }

        void setDisplayText (const juce::String& t)
        {
            if (text != t)
            {
                text = t;
                repaint();
            }
        }

        void paint (juce::Graphics& g) override
        {
            if (inlineEditor != nullptr && inlineEditor->isVisible())
                return;

            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = owner.currentScale();
            const float rad = std::clamp (5.0f * s, 3.0f, 9.0f);
            const bool active = owner.isParamEffectivelyActive (paramIndex);
            const bool compact = s < 0.70f;

            g.setColour (fieldSurface());
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent
                                                  : hovered ? strokeLine() : sectionHairline());
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.6f : 1.0f);

            const auto valCol = active
                ? readableTint (owner.semanticColourForParam (paramIndex))
                : colour::text.interpolatedWith (colour::textDim, 0.61f);
            g.setColour (valCol);
            g.setFont (monoFont (std::clamp ((compact ? 15.2f : 13.5f) * s, 8.5f, 24.0f)));
            g.drawFittedText (text, getLocalBounds().reduced (3, 0), juce::Justification::centred, 1, 0.75f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovered = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isLeftButtonDown())
                activateEditor();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                activateEditor();
                return true;
            }
            return false;
        }

        void activateEditor()
        {
            if (inlineEditor == nullptr)
            {
                inlineEditor = std::make_unique<juce::TextEditor>();
                inlineEditor->setJustification (juce::Justification::centred);
                inlineEditor->setSelectAllWhenFocused (true);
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
            inlineEditor->setFont (monoFont (std::clamp (13.0f * s, 8.5f, 22.0f)));
            inlineEditor->setColour (juce::TextEditor::backgroundColourId, fieldSurface());
            inlineEditor->setColour (juce::TextEditor::textColourId, colour::text);
            inlineEditor->setColour (juce::TextEditor::outlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            inlineEditor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            inlineEditor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            inlineEditor->setBounds (getLocalBounds().reduced (1, 1));

            juce::String initial;
            if (const auto* k = owner.knobForParam (paramIndex))
            {
                if (paramIndex == ml::diLevelIndex || paramIndex == ml::diMixIndex)
                    initial = juce::String (juce::roundToInt (k->getValue()));
                else if (paramIndex == ml::ndFrequencyIndex)
                    initial = juce::String (k->getValue(), 1);
                else
                    initial = juce::String (k->getValue(), 1);
            }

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

        MrLovendorView& owner;
        int paramIndex = 0;
        bool hovered = false;
        juce::String text;
        std::unique_ptr<juce::TextEditor> inlineEditor;
    };

    // =========================================================================================
    // Read-Only Bell Lift Display (x=313, y=321, 164x116): Q=0.85 small-signal bell preview
    // =========================================================================================
    struct MrLovendorView::BellLiftDisplay final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit BellLiftDisplay (MrLovendorView& o) : owner (o)
        {
            setInterceptsMouseClicks (false, false);
            setTitle ("Bell Lift nominal response");
            setTooltip ("Read-only nominal Q=0.85 small-signal bell lift (+1.0 dB base + Boost, up to +11.0 dB). Excludes generated 2nd/3rd harmonics, ND Output trim, and Master Volume.");
        }

        void updateState (double freqHz, double boostDb, bool ndEffective, float s)
        {
            const bool changed = std::fabs (freqHz - cachedFreq) > 0.02
                              || std::fabs (boostDb - cachedBoost) > 0.01
                              || ndEffective != cachedEffective
                              || std::fabs (s - uiScale) > 0.005f;
            if (changed)
            {
                cachedFreq = freqHz;
                cachedBoost = boostDb;
                cachedEffective = ndEffective;
                uiScale = s;
                cacheDirty = true;
                repaint();
            }
        }

        void invalidateCache() noexcept { cacheDirty = true; repaint(); }

        void resized() override { cacheDirty = true; }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / 164.0f;
            const float sy = r.getHeight() / 116.0f;
            const float s  = std::min (sx, sy);
            const bool compact = uiScale < 0.70f;
            const float rad = std::clamp (8.0f * s, 4.0f, 14.0f);

            const auto field = fieldSurface();
            const auto hair  = sectionHairline();
            const auto bellCol = cachedEffective ? readableTint (owner.ndRoleColour()) : colour::textDim;

            g.setColour (field);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hair);
            g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);

            // Header row: "BELL LIFT" (compact "Bell") + "+X.X dB" or "Off"
            const auto hdrBox = juce::Rectangle<float> (11.0f * sx, 6.0f * sy, 142.0f * sx, 18.0f * sy);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 15.0f : 10.5f) * uiScale, 7.5f, 18.0f), Weight::semibold));
            g.drawFittedText (compact ? "Bell" : "BELL LIFT",
                              hdrBox.withWidth (hdrBox.getWidth() * 0.50f).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.75f);

            const juce::String statusTxt = cachedEffective
                ? ("+" + juce::String (MrLovendorView::nominalCenterLiftDb (cachedBoost), 1) + " dB")
                : "Off";
            g.setColour (bellCol);
            g.setFont (monoFont (std::clamp ((compact ? 15.0f : 12.2f) * uiScale, 8.0f, 20.0f)));
            g.drawFittedText (statusTxt,
                              hdrBox.withTrimmedLeft (hdrBox.getWidth() * 0.45f).toNearestInt(),
                              juce::Justification::centredRight, 1, 0.75f);

            // Inner plot coords: lx=12..rx=152 (325..465), top=29 (350), mid=54 (375), baseline=80 (401)
            const float lx = 12.0f * sx;
            const float rx = 152.0f * sx;
            const float topY = 29.0f * sy;
            const float midY = 54.0f * sy;
            const float baseY = 80.0f * sy;
            const float plotW = std::max (8.0f, rx - lx);

            auto xForFreq = [&] (double f) -> float
            {
                const double norm = std::log (std::clamp (f, 30.0, 360.0) / 30.0) / std::log (12.0);
                return lx + static_cast<float> (norm) * plotW;
            };

            // Vertical log frequency guides at 60, 100, 180 Hz
            g.setColour (hair);
            for (const double f : { 60.0, 100.0, 180.0 })
            {
                const float gx = xForFreq (f);
                g.drawLine (gx, topY, gx, baseY, std::max (0.6f, 0.8f * s));
            }

            // 0 dB baseline
            g.setColour (strokeLine());
            g.drawLine (lx, baseY, rx, baseY, std::max (0.8f, 1.0f * s));

            // Dashed +6 dB mid reference line
            {
                const float dashes[2] { std::max (1.5f, 2.0f * s), std::max (2.5f, 4.0f * s) };
                g.setColour (hair);
                g.drawDashedLine ({ lx, midY, rx, midY }, dashes, 2, std::max (0.6f, 0.8f * s));
            }

            if (cacheDirty)
                rebuildPaths (lx, rx, topY, baseY, sy);

            if (cachedEffective)
            {
                // Shaded gradient under the bell curve
                const auto fillAccent = owner.ndRoleColour();
                juce::ColourGradient grad (fillAccent.withAlpha (0.38f), 0.0f, topY,
                                           fillAccent.withAlpha (0.06f), 0.0f, baseY, false);
                g.setGradientFill (grad);
                g.fillPath (cachedFillPath);

                // Dashed vertical peak indicator at ndFrequency
                const float dashes[2] { std::max (1.5f, 2.0f * s), std::max (2.0f, 3.0f * s) };
                g.setColour (bellCol);
                g.drawDashedLine ({ cachedPeakPt.x, cachedPeakPt.y, cachedPeakPt.x, baseY },
                                  dashes, 2, std::max (0.8f, 1.0f * s));
            }

            // Curve stroke (or flat line when bypassed)
            g.setColour (bellCol);
            g.strokePath (cachedStrokePath,
                          juce::PathStrokeType (std::max (1.3f, 1.9f * s),
                                                juce::PathStrokeType::curved,
                                                juce::PathStrokeType::rounded));

            // Center-frequency peak node dot
            if (cachedEffective)
            {
                const float dotR = std::max (2.0f, 3.1f * s);
                const auto dotBox = juce::Rectangle<float> (dotR * 2.0f, dotR * 2.0f).withCentre (cachedPeakPt);
                g.setColour (field);
                g.fillEllipse (dotBox);
                g.setColour (bellCol);
                g.drawEllipse (dotBox, std::max (1.2f, 1.8f * s));
            }

            // Bottom harmonic branch caption
            const auto capBox = juce::Rectangle<float> (6.0f * sx, 92.0f * sy, 152.0f * sx, 18.0f * sy);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp ((compact ? 14.0f : 11.0f) * uiScale, 7.5f, 18.0f), Weight::medium));
            g.drawFittedText (compact ? "2nd + 3rd" : "2nd + 3rd harmonics",
                              capBox.toNearestInt(), juce::Justification::centred, 1, 0.72f);
        }

        void rebuildPaths (float lx, float rx, float topY, float baseY, float sy)
        {
            cachedStrokePath.clear();
            cachedFillPath.clear();

            const float plotW = std::max (8.0f, rx - lx);
            const double liftTotal = MrLovendorView::nominalCenterLiftDb (cachedBoost);
            constexpr int kSteps = 96;

            for (int j = 0; j <= kSteps; ++j)
            {
                const double t = static_cast<double> (j) / static_cast<double> (kSteps);
                const double f = 30.0 * std::pow (12.0, t);
                const double db = cachedEffective ? MrLovendorView::nominalBellLiftDb (f, cachedFreq, liftTotal) : 0.0;
                const float px = lx + static_cast<float> (t) * plotW;
                const float py = std::clamp (baseY - static_cast<float> (db * 4.35) * sy, topY, baseY);
                if (j == 0)
                    cachedStrokePath.startNewSubPath (px, py);
                else
                    cachedStrokePath.lineTo (px, py);
            }

            if (cachedEffective)
            {
                cachedFillPath = cachedStrokePath;
                cachedFillPath.lineTo (rx, baseY);
                cachedFillPath.lineTo (lx, baseY);
                cachedFillPath.closeSubPath();

                const double peakNorm = std::log (std::clamp (cachedFreq, 30.0, 360.0) / 30.0) / std::log (12.0);
                const float peakX = lx + static_cast<float> (peakNorm) * plotW;
                const float peakY = std::clamp (baseY - static_cast<float> (liftTotal * 4.35) * sy, topY, baseY);
                cachedPeakPt = { peakX, peakY };
            }
            cacheDirty = false;
        }

        MrLovendorView& owner;
        double cachedFreq = 100.0;
        double cachedBoost = 0.0;
        bool cachedEffective = true;
        float uiScale = 1.0f;
        bool cacheDirty = true;
        juce::Path cachedStrokePath;
        juce::Path cachedFillPath;
        juce::Point<float> cachedPeakPt;
    };

    // =========================================================================================
    // Warm Analog Output VU Meter (0 VU = -18 dBFS peak sine, ~300 ms ballistics)
    // Flat dark in High Contrast & Host Bypassed; stationary numeric in Reduced Motion
    // =========================================================================================
    struct MrLovendorView::OutputVuMeter final : public juce::Component, public juce::SettableTooltipClient
    {
        OutputVuMeter()
        {
            setTitle ("Post-master Output VU meter");
            setTooltip ("Post-master output level (louder channel, 0 VU = -18 dBFS peak sine, ~300 ms response). Not gain reduction.");
        }

        void setState (float vu, bool isBypassed, bool hasSig, float s)
        {
            const bool changed = std::fabs (vu - vuDb) > 0.05f || bypassed != isBypassed || hasSignal != hasSig
                              || std::fabs (s - uiScale) > 0.01f;
            vuDb = vu;
            bypassed = isBypassed;
            hasSignal = hasSig;
            uiScale = s;
            if (changed)
                repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sx = r.getWidth() / 245.0f;
            const float sy = r.getHeight() / 123.0f;
            const float s  = std::min (sx, sy);
            const bool compact = uiScale < 0.70f;
            const bool isHighContrast = currentLook().id == "high-contrast";
            const bool useWarmPaper = (! bypassed && ! isHighContrast);
            const bool reducedMotion = setup::reducedMotionEnabled();

            // Outer recessed bezel
            const float outerRad = std::clamp (9.0f * s, 4.5f, 15.0f);
            g.setColour (fieldSurface());
            g.fillRoundedRectangle (r, outerRad);
            g.setColour (strokeLine());
            g.drawRoundedRectangle (r.reduced (0.5f), outerRad, std::max (1.0f, 1.3f * s));

            // Inner VU window (4 px inset in 245x123 logical grid -> 237x115)
            const auto inner = juce::Rectangle<float> (4.0f * sx, 4.0f * sy, 237.0f * sx, 115.0f * sy);
            const float innerRad = std::clamp (5.0f * s, 3.0f, 10.0f);

            juce::Colour inkCol;
            juce::Colour hotCol;
            if (useWarmPaper)
            {
                // Warm vintage parchment radial gradient derived purely from registered tokens
                const juce::Colour creamBase = colour::pianoWhite.brighter (0.90f);
                const juce::Colour warmGold  = colour::warning.brighter (currentLook().dark ? 0.42f : 0.62f);
                const juce::Colour pCenter   = creamBase.interpolatedWith (warmGold, 0.22f);
                const juce::Colour pMid      = creamBase.interpolatedWith (warmGold, 0.36f).darker (0.03f);
                const juce::Colour pEdge     = colour::pianoWhite.interpolatedWith (warmGold, 0.48f).darker (0.12f);

                juce::ColourGradient paperGrad (pCenter,
                                                inner.getX() + inner.getWidth() * 0.48f,
                                                inner.getY() + inner.getHeight() * 0.28f,
                                                pEdge,
                                                inner.getX() + inner.getWidth() * 1.15f,
                                                inner.getY() + inner.getHeight() * 0.98f,
                                                true);
                paperGrad.addColour (0.52, pMid);
                g.setGradientFill (paperGrad);
                g.fillRoundedRectangle (inner, innerRad);

                inkCol = colour::pianoBlack.interpolatedWith (colour::warning, 0.10f);
                hotCol = colour::danger.darker (0.36f);
            }
            else
            {
                g.setColour (fieldSurface());
                g.fillRoundedRectangle (inner, innerRad);
                inkCol = colour::text;
                hotCol = colour::danger;
            }
            g.setColour (sectionHairline());
            g.drawRoundedRectangle (inner.reduced (0.5f), innerRad, 1.0f);

            // Top micro-labels: "OUTPUT VU" (left) and "0 VU = -18 dBFS" (right, compact "-18 = 0 VU")
            const auto topHdr = juce::Rectangle<float> (13.0f * sx, 9.0f * sy, 219.0f * sx, 16.0f * sy);
            g.setColour (inkCol);
            g.setFont (font (std::clamp ((compact ? 13.0f : 10.8f) * uiScale, 7.2f, 18.0f), Weight::semibold));
            g.drawFittedText ("OUTPUT VU",
                              topHdr.withWidth (topHdr.getWidth() * 0.46f).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.72f);

            const juce::String calTxt = compact
                ? (utf8Minus() + "18 = 0 VU")
                : ("0 VU = " + utf8Minus() + "18 dBFS");
            g.setFont (font (std::clamp ((compact ? 12.2f : 10.5f) * uiScale, 6.8f, 18.0f), Weight::medium));
            g.drawFittedText (calTxt,
                              topHdr.withTrimmedLeft (topHdr.getWidth() * 0.44f).toNearestInt(),
                              juce::Justification::centredRight, 1, 0.72f);

            // Bottom corner legends ("PEAK" / "dBFS") hidden at compact < 70%
            if (! compact)
            {
                const auto botLbl = juce::Rectangle<float> (14.0f * sx, 96.0f * sy, 217.0f * sx, 15.0f * sy);
                g.setColour (inkCol.withAlpha (0.85f));
                g.setFont (font (std::clamp (10.0f * uiScale, 7.0f, 16.0f), Weight::semibold));
                g.drawText ("PEAK", botLbl.withWidth (50.0f * sx).toNearestInt(), juce::Justification::centredLeft, false);
                g.drawText ("dBFS", botLbl.withLeft (botLbl.getRight() - 50.0f * sx).toNearestInt(), juce::Justification::centredRight, false);
            }

            // Host Bypassed state: clear flat message
            if (bypassed)
            {
                g.setColour (colour::text);
                g.setFont (font (std::clamp (18.5f * uiScale, 10.0f, 28.0f), Weight::semibold));
                g.drawFittedText ("HOST BYPASSED", inner.reduced (8.0f * s, 16.0f * s).toNearestInt(),
                                  juce::Justification::centred, 1, 0.72f);
                return;
            }

            // Reduced Motion state: stationary numeric VU readout without needle animation
            if (reducedMotion)
            {
                const float clampedVu = std::clamp (vuDb, -20.0f, 3.0f);
                const juce::String vuTxt = formatVuNumeric (vuDb, hasSignal);
                g.setColour (hasSignal && clampedVu >= 0.0f ? hotCol : inkCol);
                g.setFont (monoFont (std::clamp (20.5f * uiScale, 11.0f, 32.0f)));
                g.drawFittedText (vuTxt, inner.reduced (8.0f * s, 18.0f * s).toNearestInt(),
                                  juce::Justification::centred, 1, 0.72f);
                return;
            }

            // Analog VU arc (-20..+3 VU mapped linearly to -0.82..+0.82 rad from vertical)
            const float cx = 123.0f * sx;  // 812 - 689
            const float cy = 119.0f * sy;  // 260 - 141
            const float radius = 77.0f * s;
            const float startAng = -kVuMaxAngle;
            const float endAng   =  kVuMaxAngle;
            const float zeroAng  = MrLovendorView::vuAngleRadians (0.0f);

            juce::Path baseArc, redArc;
            baseArc.addCentredArc (cx, cy, radius, radius, 0.0f, startAng, zeroAng, true);
            redArc.addCentredArc (cx, cy, radius, radius, 0.0f, zeroAng, endAng, true);

            g.setColour (inkCol);
            g.strokePath (baseArc, juce::PathStrokeType (std::max (1.2f, 1.8f * s),
                                                         juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (hotCol);
            g.strokePath (redArc, juce::PathStrokeType (std::max (2.0f, 3.5f * s),
                                                        juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // Integer ticks (-20..+3) with major labels
            const float tickFontSz = std::clamp ((compact ? 12.2f : 10.6f) * uiScale, 6.8f, 18.0f);
            g.setFont (font (tickFontSz, Weight::semibold));
            for (int k = -20; k <= 3; ++k)
            {
                const bool major = compact
                    ? (k == -20 || k == -10 || k == 0 || k == 3)
                    : (k == -20 || k == -10 || k == -7 || k == -3 || k == 0 || k == 3);
                if (compact && ! major)
                    continue;

                const float ang = MrLovendorView::vuAngleRadians (static_cast<float> (k));
                const float sinA = std::sin (ang);
                const float cosA = std::cos (ang);
                const float rIn  = 76.0f * s;
                const float rOut = (major ? 82.0f : 79.0f) * s;
                const auto col   = (k >= 0) ? hotCol : inkCol;

                g.setColour (col);
                g.drawLine (cx + rIn * sinA, cy - rIn * cosA,
                            cx + rOut * sinA, cy - rOut * cosA,
                            std::max (0.75f, (major ? 1.45f : 0.9f) * s));

                if (major)
                {
                    const float rl = 90.5f * s;
                    const float lx = cx + rl * sinA;
                    const float ly = cy - rl * cosA;
                    const juce::String lbl = k > 0 ? ("+" + juce::String (k))
                                           : k < 0 ? ("-" + juce::String (-k))
                                                   : "0";
                    g.drawText (lbl,
                                juce::Rectangle<float> (lx - 15.0f * s, ly - 6.5f * s, 30.0f * s, 13.0f * s).toNearestInt(),
                                juce::Justification::centred, false);
                }
            }

            // Needle + pivot dome clipped cleanly inside VU window
            {
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (inner.reduced (1.0f).toNearestInt());

                const float clampedVu = hasSignal ? std::clamp (vuDb, -20.0f, 3.0f) : -20.0f;
                const float ang = MrLovendorView::vuAngleRadians (clampedVu);
                const float sinA = std::sin (ang);
                const float cosA = std::cos (ang);
                const float rBase = 5.0f * s;
                const float rTip  = 80.0f * s;

                // Subtle needle shadow
                g.setColour (inkCol.withAlpha (useWarmPaper ? 0.14f : 0.25f));
                g.drawLine (cx + 1.3f * s + rBase * sinA, cy - rBase * cosA,
                            cx + 1.3f * s + rTip * sinA,  cy - rTip * cosA,
                            std::max (1.6f, 2.8f * s));

                // Main needle
                g.setColour (inkCol);
                g.drawLine (cx + rBase * sinA, cy - rBase * cosA,
                            cx + rTip * sinA,  cy - rTip * cosA,
                            std::max (1.3f, 1.95f * s));

                // Pivot hood dome at bottom center (795..829 -> 106..140, y=247..259 -> 106..118)
                juce::Path hood;
                hood.startNewSubPath (106.0f * sx, 118.0f * sy);
                hood.quadraticTo (109.0f * sx, 106.0f * sy, 123.0f * sx, 106.0f * sy);
                hood.quadraticTo (137.0f * sx, 106.0f * sy, 140.0f * sx, 118.0f * sy);
                hood.closeSubPath();
                g.setColour (inkCol);
                g.fillPath (hood);
            }
        }

        float vuDb = -20.0f;
        bool bypassed = false;
        bool hasSignal = false;
        float uiScale = 1.0f;
    };

    // =========================================================================================
    // Resettable Post-Master CLIP Warning Button (threshold 0.999 -> resetClip)
    // =========================================================================================
    struct MrLovendorView::ClipButton final : public juce::Button
    {
        ClipButton() : juce::Button ("CLIP")
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Post-master clip indicator");
            setTooltip ("Lights when post-master output reaches 0 dBFS (0.999 linear). Click or press Space/Enter to reset.");
        }

        void setScale (float s) noexcept { uiScale = s; }
        void setLatched (bool c) noexcept { if (latched != c) { latched = c; repaint(); } }
        [[nodiscard]] bool isLatched() const noexcept { return latched; }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float s = uiScale;
            const float rad = std::clamp (6.0f * s, 3.0f, 10.0f);
            const bool compact = s < 0.70f;

            if (latched)
            {
                const auto baseFill = colour::danger.darker (0.28f);
                const auto fill = down ? baseFill.darker (0.14f)
                                       : highlighted ? baseFill.brighter (0.12f)
                                                     : baseFill;
                g.setColour (fill);
                g.fillRoundedRectangle (r, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::danger);
                g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.1f);
                g.setColour (textOnColour (fill));
            }
            else
            {
                g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (r, rad);
                g.setColour (hasKeyboardFocus (false) ? colour::accent : strokeLine());
                g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);
                g.setColour (colour::textDim);
            }

            g.setFont (font (std::clamp ((compact ? 13.5f : 11.5f) * s, 7.5f, 20.0f), Weight::semibold));
            g.drawFittedText ("CLIP", r.reduced (3.0f, 0.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.72f);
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

        float uiScale = 1.0f;
        bool latched = false;
    };

    // =========================================================================================
    // Static Pure Helpers & Persistence
    // =========================================================================================
    double MrLovendorView::nominalBellLiftDb (double freqHz, double centerHz, double totalLiftDb) noexcept
    {
        const double f  = std::max (1.0, freqHz);
        const double f0 = std::clamp (centerHz, 60.0, 180.0);
        const double lift = std::clamp (totalLiftDb, 0.0, 12.0);
        const double A  = std::pow (10.0, lift / 40.0);
        const double u  = 0.85 * (f / f0 - f0 / f);
        const double u2 = u * u;
        const double a2 = A * A;
        const double invA2 = 1.0 / std::max (1.0e-12, a2);
        return 10.0 * std::log10 ((u2 + a2) / (u2 + invA2));
    }

    double MrLovendorView::nominalCenterLiftDb (double boostDb) noexcept
    {
        return 1.0 + std::clamp (std::isfinite (boostDb) ? boostDb : 0.0, 0.0, 10.0);
    }

    float MrLovendorView::vuAngleRadians (float vuDb) noexcept
    {
        const float clamped = std::clamp (std::isfinite (vuDb) ? vuDb : -20.0f, -20.0f, 3.0f);
        const float norm = (clamped + 20.0f) / 23.0f;
        return -kVuMaxAngle + norm * (2.0f * kVuMaxAngle);
    }

    float MrLovendorView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const auto saved = static_cast<float> (props.getDoubleValue (setup::key::mrLovendorDefaultScale, static_cast<double> (defaultScale)));
        return saved > 0.0f ? clampScale (saved) : defaultScale;
    }

    void MrLovendorView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrLovendorDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrLovendorView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrLovendorDefaultScale);
        props.saveIfNeeded();
    }

    // =========================================================================================
    // Constructor & Destructor
    // =========================================================================================
    MrLovendorView::MrLovendorView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);

        knobLnf = std::make_unique<KnobLookAndFeel> (*this);

        // 1. DI section controls
        diPowerSwitch = std::make_unique<DiPowerSwitch> (*this);
        diPowerSwitch->onClick = [this]
        {
            const float next = diPowerSwitch->getToggleState() ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["diPower"] = next; }, true);
        };
        addAndMakeVisible (*diPowerSwitch);

        diLevelKnob.setTitle ("DI Level");
        diLevelKnob.setTooltip ("Compensated DI color intensity (0-100%; stays level-matched at 100% Mix; double-click resets to 0%)");
        wireKnob (diLevelKnob, "diLevel", ml::diLevelIndex, 43.0f);

        diMixKnob.setTitle ("DI Mix");
        diMixKnob.setTooltip ("DI parallel dry/wet blend (0-100%; 0% leaves ND fully audible; double-click resets to 50%)");
        wireKnob (diMixKnob, "diMix", ml::diMixIndex, 32.0f);

        // 2. ND / Bass Harmonics section controls
        ndToggle = std::make_unique<NdToggleButton>();
        ndToggle->onClick = [this]
        {
            const float next = ndToggle->getToggleState() ? 0.0f : 1.0f;
            edit ([next] (model::Effect& e) { e.params["ndPower"] = next; }, true);
        };
        addAndMakeVisible (*ndToggle);

        ndFreqKnob.setSkewFactorFromMidPoint (std::sqrt (60.0 * 180.0));
        ndFreqKnob.setTitle ("ND Frequency");
        ndFreqKnob.setTooltip ("ND center frequency (60-180 Hz continuous logarithmic travel; moves the built-in +1.0 dB lift and harmonics; double-click resets to 100 Hz)");
        wireKnob (ndFreqKnob, "ndFrequency", ml::ndFrequencyIndex, 41.0f);

        ndBoostKnob.setTitle ("ND Boost");
        ndBoostKnob.setTooltip ("Additional ND low-end boost (0-10 dB) over the built-in +1.0 dB base lift (+11.0 dB max). Bypass ND to remove the base lift.");
        wireKnob (ndBoostKnob, "ndBoost", ml::ndBoostIndex, 41.0f);

        ndOutputKnob.setTitle ("ND Output");
        ndOutputKnob.setTooltip ("Clean ND branch output trim (-10 to +10 dB). Trims the ND branch only; use Master Volume for the combined output.");
        wireKnob (ndOutputKnob, "ndOutput", ml::ndOutputIndex, 32.0f);

        bellLiftDisplay = std::make_unique<BellLiftDisplay> (*this);
        addAndMakeVisible (*bellLiftDisplay);

        // 3. Master Output section controls
        helpBtn = std::make_unique<HelpButton>();
        helpBtn->onClick = [this] { showHelp(); };
        addAndMakeVisible (*helpBtn);

        vuMeter = std::make_unique<OutputVuMeter>();
        addAndMakeVisible (*vuMeter);

        clipBtn = std::make_unique<ClipButton>();
        clipBtn->onClick = [this] { resetClipLatch(); };
        addAndMakeVisible (*clipBtn);

        masterKnob.setTitle ("Master Volume");
        masterKnob.setTooltip ("Clean post-sum Master Volume (-24 to +12 dB; double-click resets to 0.0 dB). Ignored in host global bypass.");
        wireKnob (masterKnob, "masterVolume", ml::masterVolumeIndex, 32.0f);

        // 4. Inline click-to-edit readouts for all 6 continuous parameters
        const std::array<std::pair<int, const char*>, 6> roDefs { {
            { ml::diLevelIndex,      "DI Level" },
            { ml::diMixIndex,        "DI Mix" },
            { ml::ndFrequencyIndex,  "ND Frequency" },
            { ml::ndBoostIndex,      "ND Boost" },
            { ml::ndOutputIndex,     "ND Output" },
            { ml::masterVolumeIndex, "Master Volume" }
        } };
        for (const auto& [idx, name] : roDefs)
        {
            readouts[static_cast<size_t> (idx)] = std::make_unique<ValueReadout> (*this, idx, name);
            addAndMakeVisible (*readouts[static_cast<size_t> (idx)]);
        }

        // Predictable left-to-right keyboard traversal order: DI -> Bass Harmonics -> Master Output
        diPowerSwitch->setExplicitFocusOrder (1);
        diLevelKnob.setExplicitFocusOrder (2);
        readouts[ml::diLevelIndex]->setExplicitFocusOrder (3);
        diMixKnob.setExplicitFocusOrder (4);
        readouts[ml::diMixIndex]->setExplicitFocusOrder (5);
        ndToggle->setExplicitFocusOrder (6);
        ndFreqKnob.setExplicitFocusOrder (7);
        readouts[ml::ndFrequencyIndex]->setExplicitFocusOrder (8);
        ndBoostKnob.setExplicitFocusOrder (9);
        readouts[ml::ndBoostIndex]->setExplicitFocusOrder (10);
        ndOutputKnob.setExplicitFocusOrder (11);
        readouts[ml::ndOutputIndex]->setExplicitFocusOrder (12);
        helpBtn->setExplicitFocusOrder (13);
        clipBtn->setExplicitFocusOrder (14);
        masterKnob.setExplicitFocusOrder (15);
        readouts[ml::masterVolumeIndex]->setExplicitFocusOrder (16);

        // Unified v5 PluginChrome (header, footer, Controls - 8 drawer, zoom menu, 50%-200% resize grip)
        chrome = std::make_unique<PluginChrome> (*this, studio, effectId, dsp::EffectType::mrLovendor, baseWidth, baseHeight);
        chrome->onScaleRequested = [this] (float next)
        {
            if (onScaleRequested)
                onScaleRequested (clampScale (next));
        };
        chrome->onSaveDefaultScale = [] (float next) { MrLovendorView::saveDefaultScale (next); };
        chrome->onResetDefaultScale = [] { MrLovendorView::resetDefaultScale(); };
        chrome->attachToHost();

        syncKnobLookColours();
        studio.addListener (this);
        refresh();
        updateTimerState();
    }

    MrLovendorView::~MrLovendorView()
    {
        stopTimer();
        studio.removeListener (this);
        for (int idx : { ml::diLevelIndex, ml::diMixIndex, ml::ndFrequencyIndex,
                         ml::ndBoostIndex, ml::ndOutputIndex, ml::masterVolumeIndex })
            if (auto* k = knobForParam (idx))
                k->setLookAndFeel (nullptr);
    }

    // =========================================================================================
    // Semantic Roles, Model Plumbing & Direct Value Entry
    // =========================================================================================
    juce::Colour MrLovendorView::diRoleColour() const noexcept
    {
        return currentLook().id == "high-contrast" ? colour::accent : colour::band6;
    }

    juce::Colour MrLovendorView::ndRoleColour() const noexcept
    {
        return colour::accent;
    }

    juce::Colour MrLovendorView::masterRoleColour() const noexcept
    {
        return currentLook().id == "high-contrast" ? colour::accent : colour::band4;
    }

    juce::Colour MrLovendorView::semanticColourForParam (int paramIndex) const noexcept
    {
        if (paramIndex == ml::diLevelIndex || paramIndex == ml::diMixIndex)
            return diRoleColour();
        if (paramIndex == ml::masterVolumeIndex)
            return masterRoleColour();
        return ndRoleColour();
    }

    bool MrLovendorView::isParamEffectivelyActive (int paramIndex) const noexcept
    {
        if (bypassed)
            return false;
        if (paramIndex == ml::diLevelIndex || paramIndex == ml::diMixIndex)
            return diPowerOn;
        if (paramIndex == ml::ndFrequencyIndex || paramIndex == ml::ndBoostIndex || paramIndex == ml::ndOutputIndex)
            return ndPowerOn;
        return true;
    }

    ui::Knob* MrLovendorView::knobForParam (int paramIndex) noexcept
    {
        switch (paramIndex)
        {
            case ml::diLevelIndex:      return &diLevelKnob;
            case ml::diMixIndex:        return &diMixKnob;
            case ml::ndFrequencyIndex:  return &ndFreqKnob;
            case ml::ndBoostIndex:      return &ndBoostKnob;
            case ml::ndOutputIndex:     return &ndOutputKnob;
            case ml::masterVolumeIndex: return &masterKnob;
            default:                    return nullptr;
        }
    }

    const ui::Knob* MrLovendorView::knobForParam (int paramIndex) const noexcept
    {
        return const_cast<MrLovendorView*> (this)->knobForParam (paramIndex);
    }

    MrLovendorView::ValueReadout* MrLovendorView::readoutForParam (int paramIndex) noexcept
    {
        if (paramIndex < 0 || paramIndex >= static_cast<int> (readouts.size()))
            return nullptr;
        return readouts[static_cast<size_t> (paramIndex)].get();
    }

    const MrLovendorView::ValueReadout* MrLovendorView::readoutForParam (int paramIndex) const noexcept
    {
        return const_cast<MrLovendorView*> (this)->readoutForParam (paramIndex);
    }

    model::Effect* MrLovendorView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrLovendorView::effect() const { return studio.project().findEffect (effectId); }

    int MrLovendorView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    float MrLovendorView::readParam (const char* id, float fallback) const
    {
        if (const auto* e = effect())
            if (const auto it = e->params.find (id); it != e->params.end() && std::isfinite (it->second))
                return it->second;
        return fallback;
    }

    void MrLovendorView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
        {
            fn (*e);
            studio.changed();
        }
    }

    void MrLovendorView::wireKnob (ui::Knob& knob, const char* paramId, int paramIndex, float ringRadius)
    {
        const float halfBox = (ringRadius >= 42.0f) ? 51.0f : (ringRadius >= 40.0f ? 50.0f : 41.0f);
        knob.getProperties().set ("mvsParamIndex", paramIndex);
        knob.getProperties().set ("mvsRingRadius", static_cast<double> (ringRadius));
        knob.getProperties().set ("mvsHalfBox", static_cast<double> (halfBox));
        knob.setLookAndFeel (knobLnf.get());
        knob.setRotaryParameters (juce::degreesToRadians (kKnobStartDeg),
                                  juce::degreesToRadians (kKnobEndDeg), true);

        knob.onDragStart = [this, paramId]
        {
            studio.checkpoint();
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, true);
        };
        knob.onDragEnd = [this, paramId]
        {
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, paramId, false);
        };
        knob.onValueChange = [this, &knob, paramId, paramIndex]
        {
            const float v = static_cast<float> (knob.getValue());
            edit ([paramId, v] (model::Effect& e) { e.params[paramId] = v; }, false);
            if (auto* ro = readoutForParam (paramIndex))
                ro->setDisplayText (formattedReadoutForParam (paramIndex));
            if ((paramIndex == ml::ndFrequencyIndex || paramIndex == ml::ndBoostIndex) && bellLiftDisplay != nullptr)
                bellLiftDisplay->updateState (ndFreqKnob.getValue(), ndBoostKnob.getValue(), ndPowerOn && ! bypassed, currentScale());
            repaint();
        };
        addAndMakeVisible (knob);
    }

    bool MrLovendorView::commitValueText (int paramIndex, const juce::String& text)
    {
        auto* k = knobForParam (paramIndex);
        const char* paramId = paramIdForIndex (paramIndex);
        if (k == nullptr || paramId == nullptr)
            return false;

        double parsed = 0.0;
        if (! parseNumericInput (text, parsed))
            return false;

        const double clamped = std::clamp (parsed, k->getMinimum(), k->getMaximum());
        const int ch = channel();
        studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, true);
        k->setValue (clamped, juce::dontSendNotification);
        edit ([paramId, v = static_cast<float> (clamped)] (model::Effect& e) { e.params[paramId] = v; }, false);
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, paramId, false);
        refreshReadouts();
        if (bellLiftDisplay != nullptr)
            bellLiftDisplay->updateState (ndFreqKnob.getValue(), ndBoostKnob.getValue(), ndPowerOn && ! bypassed, currentScale());
        repaint();
        return true;
    }

    void MrLovendorView::openReadoutEditor (int paramIndex)
    {
        if (auto* ro = readoutForParam (paramIndex))
            ro->activateEditor();
    }

    juce::String MrLovendorView::formattedReadoutForParam (int paramIndex) const
    {
        const auto* k = knobForParam (paramIndex);
        if (k == nullptr)
            return {};
        const double v = k->getValue();
        switch (paramIndex)
        {
            case ml::diLevelIndex:
            case ml::diMixIndex:
                return formatPercent (v);
            case ml::ndFrequencyIndex:
                return formatHz (v);
            case ml::ndBoostIndex:
            case ml::ndOutputIndex:
            case ml::masterVolumeIndex:
                return formatDb (v, true);
            default:
                return {};
        }
    }

    juce::String MrLovendorView::bellLiftStatusText() const
    {
        if (! ndPowerOn || bypassed)
            return "Off";
        return "+" + juce::String (nominalCenterLiftDb (ndBoostKnob.getValue()), 1) + " dB";
    }

    void MrLovendorView::refreshReadouts()
    {
        for (int idx : { ml::diLevelIndex, ml::diMixIndex, ml::ndFrequencyIndex,
                         ml::ndBoostIndex, ml::ndOutputIndex, ml::masterVolumeIndex })
            if (auto* ro = readoutForParam (idx))
                ro->setDisplayText (formattedReadoutForParam (idx));
    }

    void MrLovendorView::syncKnobLookColours()
    {
        for (int idx : { ml::diLevelIndex, ml::diMixIndex, ml::ndFrequencyIndex,
                         ml::ndBoostIndex, ml::ndOutputIndex, ml::masterVolumeIndex })
        {
            if (auto* k = knobForParam (idx))
            {
                k->setColour (juce::Slider::rotarySliderFillColourId, semanticColourForParam (idx));
                k->repaint();
            }
        }
    }

    void MrLovendorView::lookAndFeelChanged()
    {
        syncKnobLookColours();
        if (bellLiftDisplay != nullptr)
            bellLiftDisplay->invalidateCache();
        if (diPowerSwitch != nullptr)
            diPowerSwitch->repaint();
        if (ndToggle != nullptr)
            ndToggle->repaint();
        if (helpBtn != nullptr)
            helpBtn->repaint();
        if (vuMeter != nullptr)
            vuMeter->repaint();
        if (clipBtn != nullptr)
            clipBtn->repaint();
        for (auto& ro : readouts)
            if (ro != nullptr)
                ro->repaint();
        repaint();
    }

    // =========================================================================================
    // Telemetry Preview, Help, Chrome Inspection & Geometry Accessors
    // =========================================================================================
    void MrLovendorView::setPreviewTelemetry (float vuDb, float peakLeftDb, float peakRightDb, bool clipped)
    {
        previewActive = true;
        previewTel.vuDb = vuDb;
        previewTel.peakLeftDb = peakLeftDb;
        previewTel.peakRightDb = peakRightDb;
        previewTel.clipped = clipped;
        previewTel.hasSignal = std::max (peakLeftDb, peakRightDb) > -90.0f || vuDb > -39.0f;
        shownVuDb = vuDb;
        if (vuMeter != nullptr)
            vuMeter->setState (shownVuDb, bypassed, previewTel.hasSignal, currentScale());
        if (clipBtn != nullptr)
            clipBtn->setLatched (clipped);
        repaint();
    }

    void MrLovendorView::clearPreviewTelemetry()
    {
        previewActive = false;
        previewTel = {};
        shownVuDb = -20.0f;
        if (vuMeter != nullptr)
            vuMeter->setState (shownVuDb, bypassed, liveTel.hasSignal, currentScale());
        if (clipBtn != nullptr)
            clipBtn->setLatched (liveTel.clipped);
        repaint();
    }

    std::unique_ptr<juce::Component> MrLovendorView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-lovendor");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    void MrLovendorView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-lovendor");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr Lovendor: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)),
                          std::max (240, std::min (640, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr Lovendor - Help";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.componentToCentreAround = this;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = o.launchAsync();
    }

    void MrLovendorView::setControlsDrawerOpen (bool open)
    {
        if (chrome != nullptr)
            chrome->setControlsDrawerOpen (open);
    }

    bool MrLovendorView::isControlsDrawerOpen() const noexcept
    {
        return chrome != nullptr && chrome->isControlsDrawerOpen();
    }

    int MrLovendorView::controlsDrawerParamCount() const noexcept
    {
        return chrome != nullptr ? chrome->controlsDrawerParamCount() : 0;
    }

    juce::String MrLovendorView::currentPresetLabel() const
    {
        return chrome != nullptr ? chrome->currentPresetLabel() : juce::String ("Init / First Lift");
    }

    void MrLovendorView::selectBank (int bankIndex)
    {
        if (chrome != nullptr)
            chrome->selectBank (bankIndex);
    }

    void MrLovendorView::copyActiveBankToOther()
    {
        if (chrome != nullptr)
            chrome->copyActiveBankToOther();
    }

    void MrLovendorView::restoreActiveBankToPreset()
    {
        if (chrome != nullptr)
            chrome->restoreActiveBankToPreset();
    }

    bool MrLovendorView::isClipLatched() const noexcept
    {
        return clipBtn != nullptr && clipBtn->isLatched();
    }

    juce::Button& MrLovendorView::ndToggleButton() noexcept { return *ndToggle; }
    juce::Button& MrLovendorView::diPowerButton() noexcept { return *diPowerSwitch; }
    juce::Button& MrLovendorView::clipResetButton() noexcept { return *clipBtn; }
    juce::Button& MrLovendorView::helpButton() noexcept { return *helpBtn; }

    juce::Rectangle<int> MrLovendorView::bellLiftBounds() const noexcept
    {
        return bellLiftDisplay != nullptr ? bellLiftDisplay->getBounds() : juce::Rectangle<int>();
    }

    juce::Rectangle<int> MrLovendorView::vuMeterBounds() const noexcept
    {
        return vuMeter != nullptr ? vuMeter->getBounds() : juce::Rectangle<int>();
    }

    juce::Rectangle<int> MrLovendorView::knobBoundsForParam (int paramIndex) const noexcept
    {
        if (const auto* k = knobForParam (paramIndex))
            return k->getBounds();
        return {};
    }

    juce::Rectangle<int> MrLovendorView::readoutBoundsForParam (int paramIndex) const noexcept
    {
        if (const auto* ro = readoutForParam (paramIndex))
            return ro->getBounds();
        return {};
    }

    void MrLovendorView::resetClipLatch()
    {
        if (previewActive)
        {
            previewTel.clipped = false;
            if (clipBtn != nullptr)
                clipBtn->setLatched (false);
            repaint();
            return;
        }
        if (const auto* fx = studio.player().builtInEffect (effectId))
            ml::resetClip (const_cast<dsp::Effect&> (*fx));   // lock-free latch owned by the audio thread's atomics
        liveTel.clipped = false;
        if (clipBtn != nullptr)
            clipBtn->setLatched (false);
        repaint();
    }

    // =========================================================================================
    // Model Sync & 30 Hz UI Telemetry Timer
    // =========================================================================================
    void MrLovendorView::projectChanged() { refresh(); }

    void MrLovendorView::visibilityChanged() { updateTimerState(); }
    void MrLovendorView::parentHierarchyChanged() { updateTimerState(); }

    void MrLovendorView::updateTimerState()
    {
        if (isShowing())
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else if (isTimerRunning())
        {
            stopTimer();
        }
    }

    void MrLovendorView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;

        bypassed  = e->bypassed;
        diPowerOn = readParam ("diPower", 0.0f) >= 0.5f;
        ndPowerOn = readParam ("ndPower", 1.0f) >= 0.5f;

        if (chrome != nullptr)
            chrome->refreshFromModel();

        if (diPowerSwitch != nullptr)
        {
            diPowerSwitch->setToggleState (diPowerOn, juce::dontSendNotification);
            diPowerSwitch->repaint();
        }
        if (ndToggle != nullptr)
        {
            ndToggle->setToggleState (ndPowerOn, juce::dontSendNotification);
            ndToggle->setHostBypassed (bypassed);
            ndToggle->repaint();
        }

        if (! diLevelKnob.isMouseButtonDown())
            diLevelKnob.setValue (readParam ("diLevel", 0.0f), juce::dontSendNotification);
        if (! diMixKnob.isMouseButtonDown())
            diMixKnob.setValue (readParam ("diMix", 50.0f), juce::dontSendNotification);
        if (! ndFreqKnob.isMouseButtonDown())
            ndFreqKnob.setValue (readParam ("ndFrequency", 100.0f), juce::dontSendNotification);
        if (! ndBoostKnob.isMouseButtonDown())
            ndBoostKnob.setValue (readParam ("ndBoost", 0.0f), juce::dontSendNotification);
        if (! ndOutputKnob.isMouseButtonDown())
            ndOutputKnob.setValue (readParam ("ndOutput", 0.0f), juce::dontSendNotification);
        if (! masterKnob.isMouseButtonDown())
            masterKnob.setValue (readParam ("masterVolume", 0.0f), juce::dontSendNotification);

        syncKnobLookColours();
        refreshReadouts();

        if (bellLiftDisplay != nullptr)
            bellLiftDisplay->updateState (ndFreqKnob.getValue(), ndBoostKnob.getValue(), ndPowerOn && ! bypassed, currentScale());

        if (vuMeter != nullptr)
        {
            const auto& activeTel = previewActive ? previewTel : liveTel;
            vuMeter->setState (previewActive ? previewTel.vuDb : shownVuDb, bypassed, activeTel.hasSignal, currentScale());
        }

        repaint();
    }

    void MrLovendorView::timerCallback()
    {
        if (! isShowing())
        {
            stopTimer();
            return;
        }

        if (chrome != nullptr)
            chrome->syncAutomatedValues();

        bool anyAutoChanged = false;
        if (const int ch = channel(); ch >= 0)
        {
            auto followKnob = [this, ch, &anyAutoChanged] (ui::Knob& k, const char* id)
            {
                if (! k.isMouseButtonDown())
                {
                    if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, id))
                    {
                        if (std::abs (k.getValue() - static_cast<double> (*v)) > 1.0e-4)
                        {
                            k.setValue (*v, juce::dontSendNotification);
                            anyAutoChanged = true;
                        }
                    }
                }
            };
            followKnob (diLevelKnob, "diLevel");
            followKnob (diMixKnob, "diMix");
            followKnob (ndFreqKnob, "ndFrequency");
            followKnob (ndBoostKnob, "ndBoost");
            followKnob (ndOutputKnob, "ndOutput");
            followKnob (masterKnob, "masterVolume");

            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "diPower"))
            {
                const bool nextDi = *v >= 0.5f;
                if (nextDi != diPowerOn)
                {
                    diPowerOn = nextDi;
                    if (diPowerSwitch != nullptr)
                        diPowerSwitch->setToggleState (diPowerOn, juce::dontSendNotification);
                    anyAutoChanged = true;
                }
            }
            if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, "ndPower"))
            {
                const bool nextNd = *v >= 0.5f;
                if (nextNd != ndPowerOn)
                {
                    ndPowerOn = nextNd;
                    if (ndToggle != nullptr)
                        ndToggle->setToggleState (ndPowerOn, juce::dontSendNotification);
                    anyAutoChanged = true;
                }
            }
        }

        if (anyAutoChanged)
        {
            refreshReadouts();
            if (bellLiftDisplay != nullptr)
                bellLiftDisplay->updateState (ndFreqKnob.getValue(), ndBoostKnob.getValue(), ndPowerOn && ! bypassed, currentScale());
            repaint();
        }

        if (previewActive)
            return;

        ml::Telemetry next;
        if (! bypassed)
        {
            if (const auto* fx = studio.player().builtInEffect (effectId))
                next = ml::readTelemetry (*fx);
        }

        const bool reducedMotion = setup::reducedMotionEnabled();
        const float targetVu = next.hasSignal ? next.vuDb : -20.0f;
        const float nextShown = reducedMotion ? targetVu : (shownVuDb + (targetVu - shownVuDb) * 0.35f);

        const bool peaksChanged = std::fabs (next.peakLeftDb - liveTel.peakLeftDb) > 0.1f
                               || std::fabs (next.peakRightDb - liveTel.peakRightDb) > 0.1f
                               || next.clipped != liveTel.clipped
                               || next.hasSignal != liveTel.hasSignal;
        const bool vuChanged = std::fabs (nextShown - shownVuDb) > 0.05f;

        liveTel = next;
        shownVuDb = nextShown;

        if (vuMeter != nullptr)
            vuMeter->setState (shownVuDb, bypassed, liveTel.hasSignal, currentScale());
        if (clipBtn != nullptr)
            clipBtn->setLatched (liveTel.clipped);

        if (peaksChanged || vuChanged)
            repaint (cachedMasterCard.isEmpty() ? getLocalBounds() : cachedMasterCard);
    }

    void MrLovendorView::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() && chrome != nullptr)
            chrome->showZoomMenu (e.getScreenPosition());
    }

    bool MrLovendorView::keyPressed (const juce::KeyPress& k)
    {
        if (k.getModifiers().isCommandDown())
        {
            const auto ch = k.getTextCharacter();
            if (ch == '+' || ch == '=')
            {
                if (onScaleRequested)
                    onScaleRequested (clampScale (currentScale() + 0.25f));
                return true;
            }
            if (ch == '-' || ch == '_')
            {
                if (onScaleRequested)
                    onScaleRequested (clampScale (currentScale() - 0.25f));
                return true;
            }
            if (ch == '0')
            {
                if (onScaleRequested)
                    onScaleRequested (defaultScale);
                return true;
            }
        }
        return false;
    }

    // =========================================================================================
    // Unified Body Geometry (single source of truth for paint, child bounds, hit areas & focus)
    // =========================================================================================
    MrLovendorView::BodyGeom MrLovendorView::computeBodyGeom() const noexcept
    {
        const float cs = currentScale();
        const auto ca = chrome != nullptr
            ? chrome->contentArea (getLocalBounds(), cs)
            : juce::Rectangle<int> (12, 79, std::max (40, getWidth() - 24), std::max (40, getHeight() - 128));

        BodyGeom g;
        g.content = ca;
        g.ox = static_cast<float> (ca.getX());
        g.oy = static_cast<float> (ca.getY());
        g.sx = static_cast<float> (ca.getWidth()) / 936.0f;  // 12..948 logical
        g.sy = static_cast<float> (ca.getHeight()) / 378.0f; // 79..457 logical
        g.s  = std::min (g.sx, g.sy);
        return g;
    }

    void MrLovendorView::resized()
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->layout (getLocalBounds(), cs);

        const auto bg = computeBodyGeom();
        cachedMasterCard = bg.rect (675.0f, 79.0f, 273.0f, 378.0f).expanded (2);

        // Panel header right controls
        if (diPowerSwitch != nullptr)
        {
            diPowerSwitch->setScale (cs);
            diPowerSwitch->setBounds (bg.rect (148.0f, 89.0f, 126.0f, 32.0f));
        }

        if (ndToggle != nullptr)
        {
            ndToggle->setScale (cs);
            ndToggle->setBounds (bg.rect (500.0f, 89.0f, 149.0f, 32.0f));
        }

        if (helpBtn != nullptr)
        {
            helpBtn->setScale (cs);
            helpBtn->setBounds (bg.rect (871.0f, 90.0f, 63.0f, 30.0f));
        }

        // Exact v5.1 knob centers and non-overlapping readout boxes
        auto placeDial = [&] (int paramIndex, float cx, float cy, float halfBox, float roW, float roCy)
        {
            if (auto* k = knobForParam (paramIndex))
            {
                const float side = 2.0f * halfBox * bg.s;
                k->setBounds (juce::roundToInt (bg.px (cx) - side * 0.5f),
                              juce::roundToInt (bg.py (cy) - side * 0.5f),
                              std::max (24, juce::roundToInt (side)),
                              std::max (24, juce::roundToInt (side)));
            }
            if (auto* ro = readoutForParam (paramIndex))
                ro->setBounds (bg.rect (cx - roW * 0.5f, roCy - 12.0f, roW, 24.0f));
        };

        placeDial (ml::diLevelIndex,      149.0f, 216.0f, 51.0f, 108.0f, 280.0f);
        placeDial (ml::diMixIndex,        149.0f, 371.0f, 41.0f,  99.0f, 425.0f);
        placeDial (ml::ndFrequencyIndex,  392.0f, 216.0f, 50.0f, 110.0f, 280.0f);
        placeDial (ml::ndBoostIndex,      569.0f, 216.0f, 50.0f, 110.0f, 280.0f);
        placeDial (ml::ndOutputIndex,     569.0f, 371.0f, 41.0f, 108.0f, 425.0f);
        placeDial (ml::masterVolumeIndex, 812.0f, 371.0f, 41.0f, 110.0f, 425.0f);

        // Read-only Bell Lift plot (313, 321, 164x116)
        if (bellLiftDisplay != nullptr)
        {
            bellLiftDisplay->setBounds (bg.rect (313.0f, 321.0f, 164.0f, 116.0f));
            bellLiftDisplay->updateState (ndFreqKnob.getValue(), ndBoostKnob.getValue(), ndPowerOn && ! bypassed, cs);
        }

        // Output VU meter (689, 141, 245x123)
        if (vuMeter != nullptr)
        {
            vuMeter->setBounds (bg.rect (689.0f, 141.0f, 245.0f, 123.0f));
            const auto& activeTel = previewActive ? previewTel : liveTel;
            vuMeter->setState (previewActive ? previewTel.vuDb : shownVuDb, bypassed, activeTel.hasSignal, cs);
        }

        // Stereo peak boxes + resettable CLIP button (y=272, h=28)
        peakLeftRect  = bg.rect (689.0f, 272.0f, 85.0f, 28.0f);
        peakRightRect = bg.rect (780.0f, 272.0f, 85.0f, 28.0f);
        if (clipBtn != nullptr)
        {
            clipBtn->setScale (cs);
            clipBtn->setBounds (bg.rect (871.0f, 272.0f, 63.0f, 28.0f));
        }
    }

    // =========================================================================================
    // Paint
    // =========================================================================================
    void MrLovendorView::paint (juce::Graphics& g)
    {
        const float cs = currentScale();
        if (chrome != nullptr)
            chrome->paint (g, getLocalBounds(), cs, true);

        const auto bg = computeBodyGeom();
        const float s = bg.s;
        const bool compact = cs < 0.70f;
        const auto& lk = currentLook();
        const auto hair = sectionHairline();
        const float cardRad = std::clamp (11.0f * s, 6.0f, 18.0f);

        // Draw the three aligned v5.1 panels (DI Color, Bass Harmonics, Master Output)
        auto drawPanelCard = [&] (float x, float w, const juce::String& title, juce::Colour roleCol,
                                  int iconKind, float titleMaxW)
        {
            const auto card = bg.rectF (x, 79.0f, w, 378.0f);
            if (lk.glow)
            {
                g.setColour (roleCol.withAlpha (0.20f));
                g.drawRoundedRectangle (card.expanded (1.0f * s), cardRad + 1.0f, 2.0f * s);
            }

            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, cardRad);

            // Subtle tinted header wash (y=80..127)
            const auto hdrWash = bg.rectF (x + 1.0f, 80.0f, w - 2.0f, 47.0f);
            g.setColour (colour::raised.interpolatedWith (roleCol, 0.045f));
            g.fillRoundedRectangle (hdrWash, std::clamp (10.0f * s, 5.0f, 16.0f));

            // Card border
            g.setColour (hair);
            g.drawRoundedRectangle (card.reduced (0.5f), cardRad, 1.0f);

            // Top 2 px role accent bar
            g.setColour (roleCol);
            g.drawLine (bg.px (x + 12.0f), bg.py (80.0f), bg.px (x + w - 12.0f), bg.py (80.0f), std::max (1.5f, 2.0f * s));

            // Header icon badge (x+13, y=91, 28x28, rx=7)
            const auto badge = bg.rectF (x + 13.0f, 91.0f, 28.0f, 28.0f);
            const float bRad = std::clamp (7.0f * s, 4.0f, 12.0f);
            g.setColour (colour::raised.interpolatedWith (roleCol, 0.09f));
            g.fillRoundedRectangle (badge, bRad);
            g.setColour (colour::raised.interpolatedWith (roleCol, 0.30f));
            g.drawRoundedRectangle (badge.reduced (0.5f), bRad, 1.0f);

            const float icSz = std::clamp (18.5f * s, 10.0f, 32.0f);
            const auto icBox = badge.withSizeKeepingCentre (icSz, icSz);
            const auto icCol = readableTint (roleCol);
            if (iconKind == 0)
                drawVectorIcon24 (g, diHeaderIconPath(), icBox, icCol, 1.85f);
            else if (iconKind == 1)
                drawVectorIcon24 (g, bassHeaderIconPath(), icBox, icCol, 1.85f);
            else
                tabler::draw (g, tabler::Icon::gauge, icBox, icCol, 1.85f);

            // Section title
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((compact ? 17.5f : 15.0f) * cs, 9.0f, 26.0f), Weight::semibold));
            g.drawFittedText (title, bg.rect (x + 49.0f, 91.0f, titleMaxW, 28.0f),
                              juce::Justification::centredLeft, 1, 0.72f);

            // Section header divider at y=130
            g.setColour (hair);
            g.drawLine (bg.px (x + 13.0f), bg.py (130.0f), bg.px (x + w - 13.0f), bg.py (130.0f), 1.0f);
        };

        drawPanelCard (12.0f,  274.0f, "DI Color",                           diRoleColour(),     0,  86.0f);
        drawPanelCard (298.0f, 365.0f, compact ? "Bass"   : "Bass Harmonics", ndRoleColour(),     1, 148.0f);
        drawPanelCard (675.0f, 273.0f, compact ? "Master" : "Master Output",  masterRoleColour(), 2, 142.0f);

        // Dial labels & secondary captions
        const auto lblFont = font (std::clamp ((compact ? 16.5f : 13.5f) * cs, 8.5f, 24.0f), Weight::semibold);
        const auto capFont = font (std::clamp (11.2f * cs, 7.5f, 18.0f), Weight::medium);

        auto drawDialLabel = [&] (float cx, float baselineY, const juce::String& name, int paramIndex)
        {
            const bool active = isParamEffectivelyActive (paramIndex);
            g.setColour (active ? colour::text : colour::text.interpolatedWith (colour::textDim, 0.54f));
            g.setFont (lblFont);
            g.drawFittedText (name, bg.rect (cx - 72.0f, baselineY - 14.0f, 144.0f, 20.0f),
                              juce::Justification::centred, 1, 0.72f);
        };

        auto drawCaption = [&] (float cx, float baselineY, const juce::String& text)
        {
            if (compact)
                return;
            g.setColour (colour::textDim);
            g.setFont (capFont);
            g.drawFittedText (text, bg.rect (cx - 76.0f, baselineY - 11.0f, 152.0f, 16.0f),
                              juce::Justification::centred, 1, 0.75f);
        };

        drawDialLabel (149.0f, 151.0f, "Level",         ml::diLevelIndex);
        drawDialLabel (149.0f, 320.0f, "Mix",           ml::diMixIndex);
        drawDialLabel (392.0f, 151.0f, "Frequency",     ml::ndFrequencyIndex);
        drawDialLabel (569.0f, 151.0f, "Boost",         ml::ndBoostIndex);
        drawDialLabel (569.0f, 320.0f, "ND Output",     ml::ndOutputIndex);
        drawDialLabel (812.0f, 320.0f, "Master Volume", ml::masterVolumeIndex);

        drawCaption (149.0f, 303.0f, "Compensated color");
        drawCaption (392.0f, 303.0f, "60" + utf8EnDash() + "180 Hz");
        drawCaption (569.0f, 303.0f, "+1.0 dB base lift");
        drawCaption (149.0f, 449.0f, "DI blend only");
        drawCaption (569.0f, 449.0f, "ND branch trim");
        drawCaption (812.0f, 449.0f, "Post-sum output");

        // Stereo L/R post-master peak boxes
        const auto& tel = previewActive ? previewTel : liveTel;
        const auto chFont = font (std::clamp ((compact ? 14.5f : 12.0f) * cs, 8.0f, 20.0f), Weight::semibold);
        const auto pkFont = monoFont (std::clamp ((compact ? 14.5f : 13.0f) * cs, 8.0f, 22.0f));
        const float pkRad = std::clamp (6.0f * s, 3.0f, 10.0f);

        auto drawPeakBox = [&] (const juce::Rectangle<int>& box, const char* chName, float pkDb)
        {
            const auto rf = box.toFloat().reduced (0.5f);
            g.setColour (fieldSurface());
            g.fillRoundedRectangle (rf, pkRad);
            g.setColour (hair);
            g.drawRoundedRectangle (rf, pkRad, 1.0f);

            const auto inner = box.reduced (std::max (4, juce::roundToInt (8.0f * s)), 0);
            g.setColour (colour::textDim);
            g.setFont (chFont);
            g.drawText (chName, inner.withWidth (std::max (12, juce::roundToInt (16.0f * s))),
                        juce::Justification::centredLeft, false);

            const bool hot = ! bypassed && std::isfinite (pkDb) && pkDb >= -0.5f;
            g.setColour (bypassed ? colour::textDim : (hot ? colour::danger : colour::text));
            g.setFont (pkFont);
            const juce::String txt = bypassed ? utf8Middots() : formatPeakDb (pkDb);
            g.drawFittedText (txt, inner.withTrimmedLeft (std::max (12, juce::roundToInt (16.0f * s))),
                              juce::Justification::centredRight, 1, 0.72f);
        };

        drawPeakBox (peakLeftRect,  "L", tel.peakLeftDb);
        drawPeakBox (peakRightRect, "R", tel.peakRightDb);
    }
}
