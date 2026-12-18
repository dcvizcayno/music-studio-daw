#include "MrFabPiView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"
#include "../ThemeManager.h"
#include "../ui/LookAndFeel.h"
#include "../ui/TablerIcons.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace fp = dsp::mrFabPi;

    namespace
    {
        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr int compactHeaderPx = 32;
        constexpr int kPts = fp::spectrumPoints;

        // Non-ASCII glyphs are constructed at run time so every source literal remains pure ASCII.
        [[nodiscard]] juce::String dotChar()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b7)); }
        [[nodiscard]] juce::String timesChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00d7)); }
        [[nodiscard]] juce::String arrowChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2192)); }
        [[nodiscard]] juce::String minusChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2212)); }
        [[nodiscard]] juce::String plusMinus() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b1)); }
        [[nodiscard]] juce::String phaseChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00d8)); }
        [[nodiscard]] juce::String infChar()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x221e)); }
        [[nodiscard]] juce::String dropTri()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x25be)); }

        constexpr std::array<const char*, 10> kShapeNames {
            "Bell", "Low Shelf", "Low Cut", "High Shelf", "High Cut",
            "Notch", "Band Pass", "Tilt Shelf", "Flat Tilt", "All Pass" };
        constexpr std::array<const char*, 12> kPlaceNames {
            "Stereo", "Left", "Right", "Mid", "Side", "All",
            "Center", "L/R", "Lss/Rss", "Lsr/Rsr", "LFE", "Heights" };
        constexpr std::array<const char*, 3> kModeShort { "Zero latency", "Natural", "Linear" };
        constexpr std::array<const char*, 5> kResNames { "Low", "Medium", "High", "Very High", "Maximum" };
        constexpr std::array<const char*, 3> kCharNames { "Clean", "Subtle", "Warm" };
        constexpr std::array<double, 4> kRanges { 3.0, 6.0, 12.0, 30.0 };

        // -----------------------------------------------------------------------------------------
        // Contrast-safe token helpers (registered theme tokens only, no literal color constants).
        [[nodiscard]] double relLum (juce::Colour c) noexcept
        {
            auto lin = [] (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
            return 0.2126 * lin (c.getFloatRed()) + 0.7152 * lin (c.getFloatGreen()) + 0.0722 * lin (c.getFloatBlue());
        }
        [[nodiscard]] double contrastOf (juce::Colour a, juce::Colour b) noexcept
        {
            const double la = relLum (a) + 0.05, lb = relLum (b) + 0.05;
            return std::max (la, lb) / std::min (la, lb);
        }
        [[nodiscard]] juce::Colour accentOn (juce::Colour bg, double minRatio) noexcept
        {
            return contrastOf (colour::accent, bg) >= minRatio ? colour::accent : colour::text;
        }
        [[nodiscard]] juce::Colour hiFill (bool on) noexcept { return on ? colour::accent : colour::textDim; }
        [[nodiscard]] juce::Colour hiStroke (bool on, juce::Colour bg) noexcept { return on ? accentOn (bg, 3.0) : colour::textDim; }
        [[nodiscard]] juce::Colour hiText (bool on, juce::Colour bg) noexcept { return on ? accentOn (bg, 4.5) : colour::textDim; }
        [[nodiscard]] juce::Colour readableOn (juce::Colour bg) noexcept
        {
            if (contrastOf (colour::textDim, bg) >= 4.5)
                return colour::textDim;
            return colour::text;
        }

        // Data area and stereo meter stay dark even in light Looks (Porcelain, Paper Atelier, etc.).
        [[nodiscard]] juce::Colour plotWellBg() noexcept
        {
            return currentLook().dark
                       ? colour::canvas.interpolatedWith (colour::onContent, 0.28f)
                       : colour::onContent.interpolatedWith (colour::pianoBlack, 0.28f);
        }
        [[nodiscard]] juce::Colour plotScreenTop() noexcept { return plotWellBg().brighter (0.05f); }
        [[nodiscard]] juce::Colour plotScreenBot() noexcept { return plotWellBg().darker (0.22f); }
        [[nodiscard]] juce::Colour plotAxisInk() noexcept
        {
            const auto bg = plotWellBg();
            const auto candidate = currentLook().dark ? colour::textDim : colour::pianoWhite.interpolatedWith (colour::textDim, 0.22f);
            return contrastOf (candidate, bg) >= 4.5 ? candidate : colour::pianoWhite;
        }
        [[nodiscard]] juce::Colour plotGridMajor() noexcept
        {
            return currentLook().dark ? colour::gridBar.brighter (0.12f) : colour::pianoBlack.brighter (0.20f);
        }
        [[nodiscard]] juce::Colour plotGridMinor() noexcept
        {
            return currentLook().dark ? colour::gridBeat : colour::pianoBlack.brighter (0.09f);
        }
        [[nodiscard]] juce::Colour plotZeroLine() noexcept
        {
            return (currentLook().dark ? colour::textDim : colour::pianoWhite).withAlpha (0.52f);
        }
        [[nodiscard]] juce::Colour plotLightRing() noexcept { return colour::pianoWhite.brighter (0.25f); }

        [[nodiscard]] juce::Colour liftOnDarkPlot (juce::Colour c, double minContrast = 4.6) noexcept
        {
            const auto bg = plotWellBg();
            if (contrastOf (c, bg) >= minContrast)
                return c;
            for (int step = 1; step <= 8; ++step)
            {
                const auto lifted = c.interpolatedWith (colour::pianoWhite, static_cast<float> (step) * 0.08f);
                if (contrastOf (lifted, bg) >= minContrast)
                    return lifted;
            }
            return colour::pianoWhite;
        }

        // 8-color repeating band cycle built strictly from registered theme tokens.
        [[nodiscard]] juce::Colour fabBandColour (int bandIndex) noexcept
        {
            const int slot = ((bandIndex % 8) + 8) % 8;
            juce::Colour base = colour::band1;
            switch (slot)
            {
                case 0: base = colour::meterLow.interpolatedWith (colour::meterMid, 0.56f); break; // Lime/chartreuse
                case 1: base = colour::danger.interpolatedWith (colour::warning, 0.36f); break;    // Coral
                case 2: base = colour::solo.interpolatedWith (colour::band4, 0.32f); break;        // Sky blue
                case 3: base = colour::band2.interpolatedWith (colour::band7, 0.48f); break;       // Orchid
                case 4: base = colour::band1.interpolatedWith (colour::band2, 0.55f); break;       // Lavender
                case 5: base = colour::success.interpolatedWith (colour::band4, 0.38f); break;     // Mint/teal
                case 6: base = colour::warning.interpolatedWith (colour::band6, 0.45f); break;     // Amber
                case 7: base = colour::band7; break;                                                // Rose
                default: break;
            }
            return liftOnDarkPlot (base, 5.2);
        }

        [[nodiscard]] juce::Colour sumGoldColour (bool active) noexcept
        {
            if (! active)
                return plotAxisInk().withAlpha (0.75f);
            const auto gold = colour::meterMid.interpolatedWith (colour::warning, 0.35f)
                                              .interpolatedWith (colour::pianoWhite, currentLook().dark ? 0.24f : 0.42f);
            return liftOnDarkPlot (gold, 7.5);
        }

        [[nodiscard]] juce::Colour analyzerPreColour() noexcept
        {
            return liftOnDarkPlot (colour::pianoWhite.interpolatedWith (colour::band3, 0.14f), 6.0);
        }
        [[nodiscard]] juce::Colour analyzerPostColour() noexcept
        {
            return liftOnDarkPlot (colour::success.interpolatedWith (colour::pianoWhite, 0.32f), 6.5);
        }
        [[nodiscard]] juce::Colour analyzerScColour() noexcept
        {
            return liftOnDarkPlot (colour::warning.interpolatedWith (colour::danger, 0.32f), 6.0);
        }

        [[nodiscard]] juce::Colour cardBorderColour() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, currentLook().dark ? 0.19f : 0.17f);
        }
        [[nodiscard]] juce::Colour controlBorderColour() noexcept
        {
            return colour::panel.interpolatedWith (colour::text, currentLook().dark ? 0.27f : 0.24f);
        }

        // -----------------------------------------------------------------------------------------
        [[nodiscard]] const dsp::ParamSpec* specAt (int i)
        {
            const auto& sp = fp::specs();
            return (i >= 0 && static_cast<size_t> (i) < sp.size()) ? &sp[static_cast<size_t> (i)] : nullptr;
        }

        [[nodiscard]] bool isChoiceLike (int i)
        {
            const auto* sp = specAt (i);
            return sp != nullptr && (dsp::choiceCount (*sp) > 0 || sp->toggle);
        }

        [[nodiscard]] float sanitize (int i, float v)
        {
            const auto* sp = specAt (i);
            if (sp == nullptr)
                return 0.0f;
            if (! std::isfinite (v))
                v = sp->defaultValue;
            v = juce::jlimit (sp->min, sp->max, v);
            if (isChoiceLike (i) || i == fp::soloBandIndex)
                v = std::round (v);
            return v;
        }

        [[nodiscard]] std::map<std::string, float> captureParams (const model::Effect& e)
        {
            std::map<std::string, float> out;
            int i = 0;
            for (const auto& sp : fp::specs())
            {
                const auto it = e.params.find (sp.id);
                out[sp.id] = sanitize (i, it != e.params.end() ? it->second : sp.defaultValue);
                ++i;
            }
            return out;
        }

        [[nodiscard]] bool isSoundParam (int i) noexcept
        {
            return i != fp::activeIndex && i != fp::soloBandIndex && i != fp::analyzerFreezeIndex
                   && i != fp::pianoVisibleIndex && i != fp::channelLayoutIndex;
        }

        [[nodiscard]] bool soundEqual (const std::map<std::string, float>& a, const std::map<std::string, float>& b)
        {
            int i = 0;
            for (const auto& sp : fp::specs())
            {
                if (isSoundParam (i))
                {
                    const auto ia = a.find (sp.id);
                    const auto ib = b.find (sp.id);
                    const float va = ia != a.end() ? ia->second : sp.defaultValue;
                    const float vb = ib != b.end() ? ib->second : sp.defaultValue;
                    if (std::fabs (va - vb) > 1.0e-3f * std::max (1.0f, std::fabs (vb)))
                        return false;
                }
                ++i;
            }
            return true;
        }

        [[nodiscard]] juce::String formatHz (double hz)
        {
            if (hz >= 10000.0) return juce::String (hz / 1000.0, 2) + " kHz";
            if (hz >= 1000.0)  return juce::String (hz / 1000.0, 2) + " kHz";
            if (hz >= 100.0)   return juce::String (juce::roundToInt (hz)) + " Hz";
            return juce::String (hz, 1) + " Hz";
        }
        [[nodiscard]] juce::String formatHzShort (double hz)
        {
            if (hz >= 10000.0) return juce::String (hz / 1000.0, 1) + "k";
            if (hz >= 1000.0)  return juce::String (hz / 1000.0, 2) + "k";
            if (hz >= 100.0)   return juce::String (juce::roundToInt (hz));
            return juce::String (hz, 1);
        }
        [[nodiscard]] juce::String formatDb (double db, int decimals = 1)
        {
            double r = std::round (db * std::pow (10.0, decimals)) / std::pow (10.0, decimals);
            if (std::abs (r) < 1.0e-9)
                r = 0.0;
            return juce::String (r > 0.0 ? "+" : "") + juce::String (r, decimals).replace ("-", minusChar());
        }

        [[nodiscard]] juce::Point<float> polarDeg (float cx, float cy, float r, float degFromTop) noexcept
        {
            const float rad = degFromTop * (kPi / 180.0f);
            return { cx + r * std::sin (rad), cy - r * std::cos (rad) };
        }

        struct Scaled
        {
            virtual ~Scaled() = default;
            float ui = 1.0f;
        };

        void drawFit (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification just,
                      float px, Weight weight, float ui, float minDevicePx = 8.0f, bool mono = false, float tracking = 0.0f)
        {
            if (text.isEmpty() || r.getWidth() < 4.0f)
                return;
            const float floorPx = minDevicePx / std::max (0.05f, ui);
            float h = std::max (px, floorPx);
            auto make = [&] (float height)
            {
                auto f = mono ? monoFont (height) : font (height, weight);
                return tracking != 0.0f ? f.withExtraKerningFactor (tracking) : f;
            };
            auto widthOf = [&] (const juce::Font& f) { return juce::GlyphArrangement::getStringWidth (f, text); };
            auto f = make (h);
            while (widthOf (f) > r.getWidth() && h > floorPx * 0.999f)
            {
                h = std::max (floorPx, h * 0.94f);
                f = make (h);
                if (h <= floorPx)
                    break;
            }
            g.setFont (f);
            g.drawText (text, r, just, widthOf (f) > r.getWidth());
        }

        void drawChevronDown (juce::Graphics& g, float cx, float cy, float halfW, juce::Colour col)
        {
            juce::Path p;
            p.startNewSubPath (cx - halfW, cy - halfW * 0.45f);
            p.lineTo (cx, cy + halfW * 0.55f);
            p.lineTo (cx + halfW, cy - halfW * 0.45f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    // =========================================================================================
    struct MrFabPiView::Btn final : public juce::Button, public Scaled
    {
        enum class Kind
        {
            prev, next, presetField, restore, abSlot, copyBank, activeSwitch,
            toolbarToggle, analyzerDot, stripDropdown, stripButton,
            footerPill, footerText, footerIcon, footerLook, footerZoom
        };

        Btn (MrFabPiView& o, Kind k, const juce::String& text, const juce::String& tip, float rad = 6.0f)
            : juce::Button (text), owner (o), kind (k), radius (rad)
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setTitle (tip);
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setOn (bool on)
        {
            if (getToggleState() != on)
            {
                setToggleState (on, juce::dontSendNotification);
                repaint();
            }
        }
        void setLabel (const juce::String& t)
        {
            if (getButtonText() != t)
            {
                setButtonText (t);
                repaint();
            }
        }

        std::function<void()> onRightClick;
        float minPx = 8.0f;
        bool dimmed = false;
        bool highlightedAccent = false;
        int dotIndex = 0; // 0 Pre, 1 Post, 2 SC
        tabler::Icon leadingIcon = tabler::Icon::sliders;
        bool hasLeadingIcon = false;

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() && onRightClick)
            {
                onRightClick();
                return;
            }
            juce::Button::mouseDown (e);
        }

        void paintButton (juce::Graphics& g, bool hovering, bool down) override
        {
            g.addTransform (juce::AffineTransform::scale (ui));
            const float w = static_cast<float> (getWidth()) / ui;
            const float h = static_cast<float> (getHeight()) / ui;
            const juce::Rectangle<float> b (0.0f, 0.0f, w, h);
            const bool active = getToggleState();
            const bool byp = owner.bypassed;
            const bool enabledBtn = isEnabled() && ! dimmed;

            if (kind == Kind::activeSwitch)
            {
                const bool on = ! byp;
                const float swW = std::min (48.0f, w * 0.44f);
                const float swH = std::min (23.0f, h * 0.64f);
                const float swX = w - swW - 2.0f;
                const float swY = (h - swH) * 0.5f;
                g.setColour (colour::text);
                drawFit (g, on ? "Active" : (w < 96.0f ? "Bypass" : "Bypassed"),
                         { 0.0f, 0.0f, std::max (8.0f, swX - 8.0f), h },
                         juce::Justification::centredRight, 13.5f, Weight::semibold, ui, 8.0f);
                const juce::Rectangle<float> track (swX, swY, swW, swH);
                const float trackR = swH * 0.5f;
                g.setColour (on ? colour::accent : (hovering ? colour::controlHover : colour::control));
                g.fillRoundedRectangle (track, trackR);
                g.setColour (on ? colour::lineStrong : controlBorderColour());
                g.drawRoundedRectangle (track.reduced (0.5f), trackR, 1.0f);
                const float thumbR = swH * 0.34f;
                const float thumbCx = on ? (track.getRight() - trackR) : (track.getX() + trackR);
                g.setColour (on ? textOnColour (colour::accent) : colour::textDim);
                g.fillEllipse (thumbCx - thumbR, track.getCentreY() - thumbR, thumbR * 2.0f, thumbR * 2.0f);
                if (hasKeyboardFocus (true))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (b.reduced (1.0f), 6.0f, 1.8f);
                }
                return;
            }

            if (kind == Kind::abSlot)
            {
                const auto body = b.reduced (0.5f);
                if (active)
                {
                    g.setColour (hiFill (! byp));
                    g.fillRoundedRectangle (body, 5.0f);
                    g.setColour (textOnColour (hiFill (! byp)));
                }
                else
                {
                    if (hovering)
                    {
                        g.setColour (colour::controlHover.withAlpha (0.45f));
                        g.fillRoundedRectangle (body, 5.0f);
                    }
                    g.setColour (colour::textDim);
                }
                drawFit (g, getButtonText(), body, juce::Justification::centred, 13.5f, Weight::semibold, ui, 8.0f);
                if (hasKeyboardFocus (true))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (body.reduced (0.5f), 5.0f, 1.6f);
                }
                return;
            }

            if (kind == Kind::prev || kind == Kind::next || kind == Kind::presetField)
            {
                // Drawn inside the unified header preset pill (background painted by header; hover/focus locally).
                if (down || hovering)
                {
                    g.setColour ((down ? colour::controlDown : colour::controlHover).withAlpha (0.65f));
                    g.fillRoundedRectangle (b.reduced (1.0f), 5.0f);
                }
                if (hasKeyboardFocus (true))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (b.reduced (1.0f), 5.0f, 1.6f);
                }
                if (kind == Kind::prev || kind == Kind::next)
                {
                    const float sz = std::clamp (std::min (w, h) * 0.48f, 10.0f, 17.0f);
                    tabler::draw (g, kind == Kind::prev ? tabler::Icon::chevronLeft : tabler::Icon::chevronRight,
                                  b.withSizeKeepingCentre (sz, sz), colour::text, 1.8f);
                }
                else
                {
                    const float icSz = std::clamp (h * 0.42f, 10.0f, 15.0f);
                    tabler::draw (g, tabler::Icon::search, { 8.0f, (h - icSz) * 0.5f, icSz, icSz }, colour::textDim, 1.75f);
                    g.setColour (colour::text);
                    drawFit (g, getButtonText(), { 12.0f + icSz, 0.0f, std::max (20.0f, w - 34.0f - icSz), h },
                             juce::Justification::centredLeft, 13.2f, Weight::semibold, ui, 8.5f);
                    drawChevronDown (g, w - 13.0f, h * 0.5f, 3.8f, colour::textDim);
                }
                return;
            }

            if (kind == Kind::footerText || kind == Kind::footerIcon || kind == Kind::footerLook || kind == Kind::footerZoom)
            {
                if (hovering || down || hasKeyboardFocus (true))
                {
                    g.setColour (down ? colour::controlDown : colour::controlHover.withAlpha (0.55f));
                    g.fillRoundedRectangle (b.reduced (0.5f), 5.0f);
                }
                if (hasKeyboardFocus (true))
                {
                    g.setColour (colour::accent);
                    g.drawRoundedRectangle (b.reduced (0.8f), 5.0f, 1.6f);
                }
                const auto ink = enabledBtn ? (kind == Kind::footerLook ? colour::textDim : colour::text)
                                            : colour::textFaint;
                if (kind == Kind::footerIcon)
                {
                    const float sz = std::clamp (std::min (w, h) * 0.62f, 11.0f, 18.0f);
                    tabler::draw (g, leadingIcon, b.withSizeKeepingCentre (sz, sz), enabledBtn ? colour::textDim : colour::textFaint, 1.75f);
                }
                else if (kind == Kind::footerZoom)
                {
                    const float icSz = std::clamp (h * 0.62f, 11.0f, 16.0f);
                    tabler::draw (g, tabler::Icon::zoomIn, { 4.0f, (h - icSz) * 0.5f, icSz, icSz }, colour::textDim, 1.7f);
                    g.setColour (colour::text);
                    drawFit (g, getButtonText(), { 8.0f + icSz, 0.0f, std::max (16.0f, w - 24.0f - icSz), h },
                             juce::Justification::centredLeft, 12.5f, Weight::semibold, ui, 8.0f);
                    drawChevronDown (g, w - 10.0f, h * 0.5f, 3.4f, colour::textDim);
                }
                else
                {
                    float tx = 4.0f;
                    if (hasLeadingIcon)
                    {
                        const float icSz = std::clamp (h * 0.60f, 11.0f, 16.0f);
                        tabler::draw (g, leadingIcon, { tx, (h - icSz) * 0.5f, icSz, icSz },
                                      enabledBtn ? colour::textDim : colour::textFaint, 1.7f);
                        tx += icSz + 5.0f;
                    }
                    g.setColour (ink);
                    drawFit (g, getButtonText(), { tx, 0.0f, std::max (8.0f, w - tx - 3.0f), h },
                             hasLeadingIcon ? juce::Justification::centredLeft : juce::Justification::centred,
                             12.0f, Weight::semibold, ui, 7.8f);
                }
                return;
            }

            // Standard framed button kinds: restore, copyBank, toolbarToggle, analyzerDot, stripDropdown, stripButton, footerPill
            juce::Colour fill = down ? colour::controlDown : (hovering ? colour::controlHover : colour::control);
            juce::Colour stroke = (kind == Kind::restore || kind == Kind::copyBank || kind == Kind::footerPill)
                                      ? controlBorderColour()
                                      : cardBorderColour();
            juce::Colour ink = enabledBtn ? colour::text : colour::textDim;

            if (kind == Kind::toolbarToggle && active)
            {
                fill = hiFill (! byp);
                stroke = fill;
                ink = textOnColour (fill);
            }
            else if (kind == Kind::analyzerDot)
            {
                const juce::Colour dotCol = dotIndex == 0 ? analyzerPreColour()
                                                          : (dotIndex == 1 ? analyzerPostColour() : analyzerScColour());
                stroke = active ? colour::panel.interpolatedWith (dotCol, 0.50f) : cardBorderColour();
                ink = active ? colour::text : colour::textDim;
            }
            else if (kind == Kind::stripDropdown && highlightedAccent)
            {
                fill = colour::control.interpolatedWith (colour::accent, 0.08f);
                stroke = colour::control.interpolatedWith (colour::accent, 0.48f);
                ink = hiText (! byp, fill);
            }
            else if (active && kind == Kind::stripButton)
            {
                fill = hiFill (! byp);
                stroke = fill;
                ink = textOnColour (fill);
            }

            const auto body = b.reduced (0.5f);
            g.setColour (fill);
            g.fillRoundedRectangle (body, radius);
            g.setColour (hasKeyboardFocus (true) ? colour::accent : (hovering ? colour::lineStrong : stroke));
            g.drawRoundedRectangle (body, radius, hasKeyboardFocus (true) ? 1.8f : 1.0f);

            if (kind == Kind::restore)
            {
                const float sz = std::clamp (std::min (w, h) * 0.50f, 11.0f, 18.0f);
                tabler::draw (g, tabler::Icon::restore, body.withSizeKeepingCentre (sz, sz), colour::text, 1.8f);
            }
            else if (kind == Kind::copyBank)
            {
                const bool aToB = owner.activeAbSlot == 0;
                const float sz = std::clamp (h * 0.40f, 10.0f, 15.0f);
                g.setColour (colour::text);
                drawFit (g, aToB ? "A" : "B", { 4.0f, 0.0f, w * 0.34f, h }, juce::Justification::centred, 13.5f, Weight::semibold, ui, 8.0f);
                tabler::draw (g, tabler::Icon::copyArrowRight, body.withSizeKeepingCentre (sz, sz), colour::text, 1.8f);
                drawFit (g, aToB ? "B" : "A", { w * 0.66f - 4.0f, 0.0f, w * 0.34f, h }, juce::Justification::centred, 13.5f, Weight::semibold, ui, 8.0f);
            }
            else if (kind == Kind::analyzerDot)
            {
                const juce::Colour dotCol = dotIndex == 0 ? analyzerPreColour()
                                                          : (dotIndex == 1 ? analyzerPostColour() : analyzerScColour());
                g.setColour (active ? dotCol : colour::textDim);
                g.fillEllipse (8.5f, h * 0.5f - 3.3f, 6.6f, 6.6f);
                g.setColour (ink);
                drawFit (g, getButtonText(), { 19.0f, 0.0f, std::max (8.0f, w - 22.0f), h },
                         juce::Justification::centredLeft, 11.8f, Weight::semibold, ui, minPx);
            }
            else if (kind == Kind::stripDropdown)
            {
                g.setColour (ink);
                drawFit (g, getButtonText(), { 8.0f, 0.0f, std::max (12.0f, w - 26.0f), h },
                         juce::Justification::centred, 12.0f, Weight::semibold, ui, minPx);
                drawChevronDown (g, w - 13.0f, h * 0.5f, 3.6f, colour::textDim);
            }
            else if (kind == Kind::footerPill)
            {
                const float icSz = std::clamp (h * 0.56f, 11.0f, 15.0f);
                tabler::draw (g, leadingIcon, { 8.0f, (h - icSz) * 0.5f, icSz, icSz }, colour::textDim, 1.7f);
                g.setColour (ink);
                drawFit (g, getButtonText(), { 13.0f + icSz, 0.0f, std::max (12.0f, w - 18.0f - icSz), h },
                         juce::Justification::centredLeft, 12.0f, Weight::semibold, ui, minPx);
            }
            else
            {
                g.setColour (ink);
                drawFit (g, getButtonText(), body.reduced (4.0f, 0.0f), juce::Justification::centred, 11.8f, Weight::semibold, ui, minPx);
            }
        }

        MrFabPiView& owner;
        Kind kind;
        float radius;
    };

    // =========================================================================================
    struct MrFabPiView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrFabPiView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets this window to 100%. Right-click for sizes.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setTitle ("Resize");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (4.0f);
            const float sz = std::clamp (std::min (r.getWidth(), r.getHeight()) * 0.72f, 12.0f, 20.0f);
            tabler::draw (g, tabler::Icon::resizeCorner, r.withSizeKeepingCentre (sz, sz),
                          (hovering || dragging) ? colour::accent : colour::textDim, 1.8f);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }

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
            const float refH = owner.layoutMetrics.legacyHeight ? static_cast<float> (MrFabPiView::legacyBaseHeight)
                                                                : static_cast<float> (MrFabPiView::baseHeight);
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrFabPiView::baseWidth);
            const float dy = static_cast<float> (delta.y) / refH;
            const float next = MrFabPiView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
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
                owner.onScaleRequested (MrFabPiView::defaultScale);
        }

        MrFabPiView& owner;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    // Owner-contained non-modal overlay frame (zero top-level native modal window spawns).
    struct MrFabPiView::OverlayFrame final : public juce::Component
    {
        OverlayFrame (MrFabPiView& o, const juce::String& heading, std::unique_ptr<juce::Component> bodyComp, float mw, float mh)
            : owner (o), titleText (heading), content (std::move (bodyComp)), maxDesignW (mw), maxDesignH (mh)
        {
            setWantsKeyboardFocus (true);
            setTitle (heading);
            closeBtn.setButtonText (timesChar());
            closeBtn.setTitle ("Close " + heading);
            closeBtn.setTooltip ("Close (Escape)");
            closeBtn.setMouseCursor (juce::MouseCursor::PointingHandCursor);
            closeBtn.onClick = [this] { owner.closeOverlays(); };
            addAndMakeVisible (closeBtn);
            if (content != nullptr)
                addAndMakeVisible (*content);
        }

        void paint (juce::Graphics& g) override
        {
            // Dim backdrop contained inside MrFabPiView
            g.setColour (colour::onContent.withAlpha (0.58f));
            g.fillRect (getLocalBounds());

            const auto card = cardRect().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, 10.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card.reduced (0.5f), 10.0f, 1.2f);

            const auto hdr = card.withHeight (38.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (hdr, 10.0f);
            g.fillRect (hdr.withTrimmedTop (18.0f));
            g.setColour (colour::hairline);
            g.drawLine (card.getX() + 1.0f, hdr.getBottom(), card.getRight() - 1.0f, hdr.getBottom(), 1.0f);

            g.setColour (colour::text);
            g.setFont (font (14.5f, Weight::semibold));
            g.drawText (titleText, hdr.reduced (14.0f, 0.0f).withTrimmedRight (36.0f), juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            const auto card = cardRect();
            closeBtn.setBounds (card.getRight() - 34, card.getY() + 6, 26, 26);
            if (content != nullptr)
                content->setBounds (card.withTrimmedTop (39).reduced (1));
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! cardRect().contains (e.getPosition()))
                owner.closeOverlays();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.closeOverlays();
                return true;
            }
            return false;
        }

        [[nodiscard]] juce::Rectangle<int> cardRect() const noexcept
        {
            const int availW = std::max (240, getWidth() - 24);
            const int availH = std::max (200, getHeight() - 24);
            const int w = std::min (availW, juce::roundToInt (maxDesignW * std::max (0.65f, owner.map.s)));
            const int h = std::min (availH, juce::roundToInt (maxDesignH * std::max (0.65f, owner.map.s)));
            return getLocalBounds().withSizeKeepingCentre (w, h);
        }

        MrFabPiView& owner;
        juce::String titleText;
        std::unique_ptr<juce::Component> content;
        juce::TextButton closeBtn;
        float maxDesignW = 540.0f, maxDesignH = 480.0f;
    };

    // =========================================================================================
    namespace
    {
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

            bool keyPressed (const juce::KeyPress& k) override
            {
                if (k == juce::KeyPress::downKey || k == juce::KeyPress::pageDownKey)
                {
                    viewport.setViewPosition (0, viewport.getViewPositionY() + (k == juce::KeyPress::pageDownKey ? 180 : 44));
                    return true;
                }
                if (k == juce::KeyPress::upKey || k == juce::KeyPress::pageUpKey)
                {
                    viewport.setViewPosition (0, std::max (0, viewport.getViewPositionY() - (k == juce::KeyPress::pageUpKey ? 180 : 44)));
                    return true;
                }
                return false;
            }

            HelpPage page;
            juce::Viewport viewport;
        };
    }

    // =========================================================================================
    struct MrFabPiView::LookPickerContent final : public juce::Component
    {
        explicit LookPickerContent (MrFabPiView& o) : owner (o)
        {
            viewport.setViewedComponent (&listComp, false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
            rebuildButtons();
        }
        ~LookPickerContent() override { viewport.setViewedComponent (nullptr, false); }

        void rebuildButtons()
        {
            buttons.clear();
            listComp.removeAllChildren();
            const auto& allLooks = ui::looks();
            const auto curId = currentLook().id;
            for (const auto& lk : allLooks)
            {
                auto b = std::make_unique<juce::TextButton> ((lk.id == curId ? "* " : "") + lk.name);
                b->setTooltip (lk.mood);
                b->setClickingTogglesState (false);
                b->onClick = [this, id = lk.id]
                {
                    if (auto* tm = ThemeManager::globalInstance())
                        tm->applyConfirmedLook (id.toStdString(), true);
                    else
                    {
                        ui::applyLook (id);
                        if (auto* lnf = dynamic_cast<StudioLookAndFeel*> (&juce::LookAndFeel::getDefaultLookAndFeel()))
                            lnf->applyTokens();
                    }
                    owner.lookAndFeelChanged();
                    owner.closeOverlays();
                };
                listComp.addAndMakeVisible (*b);
                buttons.push_back (std::move (b));
            }
            resized();
        }

        void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

        void resized() override
        {
            viewport.setBounds (getLocalBounds().reduced (10));
            const int w = std::max (200, viewport.getMaximumVisibleWidth());
            const int cols = w >= 360 ? 2 : 1;
            const int gap = 8;
            const int cellW = (w - gap * (cols - 1)) / cols;
            const int cellH = 34;
            int y = 0;
            for (size_t i = 0; i < buttons.size(); ++i)
            {
                const int col = static_cast<int> (i) % cols;
                const int row = static_cast<int> (i) / cols;
                buttons[i]->setBounds (col * (cellW + gap), row * (cellH + gap), cellW, cellH);
                y = (row + 1) * (cellH + gap);
            }
            listComp.setSize (w, std::max (cellH, y + 6));
        }

        MrFabPiView& owner;
        juce::Viewport viewport;
        juce::Component listComp;
        std::vector<std::unique_ptr<juce::TextButton>> buttons;
    };

    // =========================================================================================
    struct MrFabPiView::SavePresetContent final : public juce::Component
    {
        explicit SavePresetContent (MrFabPiView& o) : owner (o)
        {
            prompt.setText ("Save current 454 sound parameters as a user preset:", juce::dontSendNotification);
            prompt.setColour (juce::Label::textColourId, colour::text);
            addAndMakeVisible (prompt);

            nameEdit.setText (owner.lastLoadedPresetName.isNotEmpty()
                                  ? (owner.lastLoadedPresetName + " Custom")
                                  : juce::String ("My Fab-pi Curve"),
                              false);
            nameEdit.setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            nameEdit.setColour (juce::TextEditor::textColourId, colour::text);
            nameEdit.setColour (juce::TextEditor::outlineColourId, colour::lineStrong);
            nameEdit.onReturnKey = [this] { commit(); };
            nameEdit.onEscapeKey = [this] { owner.closeOverlays(); };
            addAndMakeVisible (nameEdit);

            errLabel.setColour (juce::Label::textColourId, colour::danger);
            addAndMakeVisible (errLabel);

            saveBtn.setButtonText ("Save preset");
            saveBtn.onClick = [this] { commit(); };
            cancelBtn.setButtonText ("Cancel");
            cancelBtn.onClick = [this] { owner.closeOverlays(); };
            addAndMakeVisible (saveBtn);
            addAndMakeVisible (cancelBtn);
        }

        void commit()
        {
            const auto name = nameEdit.getText().trim();
            if (name.isEmpty() || name.length() > 64 || name.containsAnyOf ("/\\:*?\"<>|") || name.contains (".."))
            {
                errLabel.setText ("Use 1 to 64 characters without / \\ : * ? \" < > | or ..", juce::dontSendNotification);
                return;
            }
            owner.saveUserPreset (name);
            owner.closeOverlays();
        }

        void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (16);
            prompt.setBounds (r.removeFromTop (24));
            r.removeFromTop (8);
            nameEdit.setBounds (r.removeFromTop (30));
            r.removeFromTop (6);
            errLabel.setBounds (r.removeFromTop (20));
            auto row = r.removeFromBottom (32);
            saveBtn.setBounds (row.removeFromRight (112));
            row.removeFromRight (8);
            cancelBtn.setBounds (row.removeFromRight (86));
        }

        MrFabPiView& owner;
        juce::Label prompt, errLabel;
        juce::TextEditor nameEdit;
        juce::TextButton saveBtn, cancelBtn;
    };

    // =========================================================================================
    struct MrFabPiView::DeletePresetContent final : public juce::Component
    {
        DeletePresetContent (MrFabPiView& o, const juce::String& name) : owner (o)
        {
            prompt.setText ("Delete saved user preset \"" + name + "\"? Factory presets are never deleted.",
                            juce::dontSendNotification);
            prompt.setColour (juce::Label::textColourId, colour::text);
            prompt.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (prompt);

            delBtn.setButtonText ("Delete preset");
            delBtn.onClick = [this]
            {
                owner.deleteActiveUserPreset();
                owner.closeOverlays();
            };
            cancelBtn.setButtonText ("Cancel");
            cancelBtn.onClick = [this] { owner.closeOverlays(); };
            addAndMakeVisible (delBtn);
            addAndMakeVisible (cancelBtn);
        }

        void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (16);
            prompt.setBounds (r.removeFromTop (48));
            auto row = r.removeFromBottom (32);
            delBtn.setBounds (row.removeFromRight (120));
            row.removeFromRight (8);
            cancelBtn.setBounds (row.removeFromRight (86));
        }

        MrFabPiView& owner;
        juce::Label prompt;
        juce::TextButton delBtn, cancelBtn;
    };

    // =========================================================================================
    // Owner-contained Dynamic Detector / Spectral / Full Band detail editor overlay.
    struct MrFabPiView::BandDetailContent final : public juce::Component, private juce::Timer
    {
        struct Row
        {
            int index = -1;
            juce::Label label;
            juce::ComboBox combo;
            juce::Slider slider;
            juce::ToggleButton toggle;
            bool isChoice = false, isToggle = false;
        };

        BandDetailContent (MrFabPiView& o, int bandIdx, bool dynamicsOnly)
            : owner (o), band (juce::jlimit (0, fp::bandCount - 1, bandIdx))
        {
            const std::vector<int> offsets = dynamicsOnly
                ? std::vector<int> { fp::bDynRange, fp::bDynThresh, fp::bDynAttack, fp::bDynRelease,
                                     fp::bDynTrigger, fp::bDynScLow, fp::bDynScHigh, fp::bDynExtSc,
                                     fp::bSpectral, fp::bSpecDensity, fp::bSpecTilt }
                : std::vector<int> { fp::bEnabled, fp::bShape, fp::bFreq, fp::bGain, fp::bQ, fp::bSlope,
                                     fp::bPlace, fp::bDynRange, fp::bDynThresh, fp::bDynAttack, fp::bDynRelease,
                                     fp::bDynTrigger, fp::bDynScLow, fp::bDynScHigh, fp::bDynExtSc,
                                     fp::bSpectral, fp::bSpecDensity, fp::bSpecTilt };

            for (int off : offsets)
            {
                auto row = std::make_unique<Row>();
                row->index = fp::bandParam (band, off);
                build (*row);
                rows.push_back (std::move (row));
            }
            viewport.setViewedComponent (&content, false);
            viewport.setScrollBarsShown (true, false);
            for (auto& r : rows)
            {
                content.addAndMakeVisible (r->label);
                if (r->isChoice) content.addAndMakeVisible (r->combo);
                else if (r->isToggle) content.addAndMakeVisible (r->toggle);
                else content.addAndMakeVisible (r->slider);
            }
            addAndMakeVisible (viewport);
            sync();
            startTimerHz (10);
        }
        ~BandDetailContent() override { stopTimer(); viewport.setViewedComponent (nullptr, false); }

        void build (Row& r)
        {
            const auto* sp = specAt (r.index);
            if (sp == nullptr)
                return;
            r.label.setText (juce::String::fromUTF8 (sp->name), juce::dontSendNotification);
            r.label.setFont (font (type::body, Weight::semibold));
            r.label.setColour (juce::Label::textColourId, colour::text);
            Row* rp = &r;
            if (dsp::choiceCount (*sp) > 0)
            {
                r.isChoice = true;
                for (int i = 0; i < dsp::choiceCount (*sp); ++i)
                    r.combo.addItem (juce::String::fromUTF8 (dsp::choiceName (*sp, static_cast<float> (i)).c_str()), i + 1);
                r.combo.onChange = [this, rp] { if (! syncing) owner.setChoice (rp->index, static_cast<float> (rp->combo.getSelectedId() - 1)); };
            }
            else if (sp->toggle)
            {
                r.isToggle = true;
                r.toggle.setButtonText (juce::String::fromUTF8 (sp->name));
                r.toggle.onClick = [this, rp] { if (! syncing) owner.setChoice (rp->index, rp->toggle.getToggleState() ? 1.0f : 0.0f); };
            }
            else
            {
                r.slider.setSliderStyle (juce::Slider::LinearHorizontal);
                r.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 84, 22);
                r.slider.setRange (static_cast<double> (sp->min), static_cast<double> (sp->max), 0.0);
                if (sp->logarithmic && sp->min > 0.0f)
                    r.slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (sp->min) * sp->max));
                r.slider.setTextValueSuffix (juce::String (" ") + sp->unit);
                r.slider.setDoubleClickReturnValue (true, static_cast<double> (sp->defaultValue));
                r.slider.onDragStart = [this, rp] { dragging = true; owner.beginGesture (rp->index, true); };
                r.slider.onDragEnd = [this, rp] { owner.beginGesture (rp->index, false); dragging = false; };
                r.slider.onValueChange = [this, rp]
                {
                    if (syncing)
                        return;
                    const float v = static_cast<float> (rp->slider.getValue());
                    if (dragging)
                        owner.setParam (rp->index, v, false);
                    else
                    {
                        owner.beginGesture (rp->index, true);
                        owner.setParam (rp->index, v, false);
                        owner.beginGesture (rp->index, false);
                    }
                };
            }
        }

        void sync()
        {
            syncing = true;
            for (auto& r : rows)
            {
                const float v = owner.param (r->index);
                if (r->isChoice) r->combo.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
                else if (r->isToggle) r->toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
                else if (! r->slider.isMouseButtonDown()) r->slider.setValue (static_cast<double> (v), juce::dontSendNotification);
            }
            syncing = false;
        }

        void timerCallback() override { sync(); }
        void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

        void resized() override
        {
            viewport.setBounds (getLocalBounds().reduced (12));
            const int rowH = 32;
            const int w = std::max (200, viewport.getMaximumVisibleWidth());
            int y = 0;
            for (auto& row : rows)
            {
                row->label.setBounds (0, y, 165, rowH - 4);
                const juce::Rectangle<int> c (170, y, std::max (80, w - 174), rowH - 4);
                row->combo.setBounds (c);
                row->toggle.setBounds (c);
                row->slider.setBounds (c);
                y += rowH;
            }
            content.setSize (w, y + 8);
        }

        MrFabPiView& owner;
        int band = 0;
        juce::Viewport viewport;
        juce::Component content;
        std::vector<std::unique_ptr<Row>> rows;
        bool syncing = false, dragging = false;
    };

    // =========================================================================================
    /** "All controls" rack: every global parameter and the selected band's parameters. */
    struct MrFabPiView::Rack final : public juce::Component, private juce::Timer
    {
        struct Row
        {
            int index = -1;
            int offset = -1;
            juce::Label label;
            juce::ComboBox combo;
            juce::Slider slider;
            juce::ToggleButton toggle;
            bool isChoice = false, isToggle = false;
        };

        explicit Rack (MrFabPiView& o) : owner (o)
        {
            band = std::max (0, owner.selBand);
            bandBox.setTitle ("Band");
            for (int b = 0; b < fp::bandCount; ++b)
                bandBox.addItem ("Band " + juce::String (b + 1), b + 1);
            bandBox.setSelectedId (band + 1, juce::dontSendNotification);
            bandBox.onChange = [this] { band = bandBox.getSelectedId() - 1; repoint(); };
            addAndMakeVisible (bandBox);

            for (int i = 0; i < fp::globalParamCount; ++i)
            {
                auto row = std::make_unique<Row>();
                row->index = i;
                build (*row);
                rows.push_back (std::move (row));
            }
            for (int off = 0; off < fp::paramsPerBand; ++off)
            {
                auto row = std::make_unique<Row>();
                row->index = fp::bandParam (band, off);
                row->offset = off;
                build (*row);
                rows.push_back (std::move (row));
            }
            viewport.setViewedComponent (&content, false);
            viewport.setScrollBarsShown (true, false);
            for (auto& r : rows)
            {
                content.addAndMakeVisible (r->label);
                if (r->isChoice) content.addAndMakeVisible (r->combo);
                else if (r->isToggle) content.addAndMakeVisible (r->toggle);
                else content.addAndMakeVisible (r->slider);
            }
            addAndMakeVisible (viewport);
            sync();
            startTimerHz (10);
        }
        ~Rack() override { stopTimer(); viewport.setViewedComponent (nullptr, false); }

        void build (Row& r)
        {
            const auto* sp = specAt (r.index);
            if (sp == nullptr)
                return;
            r.label.setText (juce::String::fromUTF8 (sp->name), juce::dontSendNotification);
            r.label.setFont (font (type::body, Weight::semibold));
            r.label.setColour (juce::Label::textColourId, colour::text);
            r.label.setJustificationType (juce::Justification::centredLeft);
            Row* rp = &r;
            if (dsp::choiceCount (*sp) > 0)
            {
                r.isChoice = true;
                for (int i = 0; i < dsp::choiceCount (*sp); ++i)
                    r.combo.addItem (juce::String::fromUTF8 (dsp::choiceName (*sp, static_cast<float> (i)).c_str()), i + 1);
                r.combo.setTitle (juce::String::fromUTF8 (sp->name));
                r.combo.onChange = [this, rp]
                {
                    if (! syncing)
                        owner.setChoice (rp->index, static_cast<float> (rp->combo.getSelectedId() - 1));
                };
            }
            else if (sp->toggle)
            {
                r.isToggle = true;
                r.toggle.setButtonText ("On");
                r.toggle.setTitle (juce::String::fromUTF8 (sp->name));
                r.toggle.onClick = [this, rp] { if (! syncing) owner.setChoice (rp->index, rp->toggle.getToggleState() ? 1.0f : 0.0f); };
            }
            else
            {
                r.slider.setSliderStyle (juce::Slider::LinearHorizontal);
                r.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 86, 22);
                r.slider.setRange (static_cast<double> (sp->min), static_cast<double> (sp->max), 0.0);
                r.slider.setNumDecimalPlacesToDisplay ((sp->max - sp->min) >= 50.0f ? 1 : 2);
                if (sp->logarithmic && sp->min > 0.0f)
                    r.slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (sp->min) * sp->max));
                r.slider.setTextValueSuffix (juce::String (" ") + sp->unit);
                r.slider.setTitle (juce::String::fromUTF8 (sp->name));
                r.slider.setDoubleClickReturnValue (true, static_cast<double> (sp->defaultValue));
                r.slider.onDragStart = [this, rp] { dragging = true; owner.beginGesture (rp->index, true); };
                r.slider.onDragEnd = [this, rp] { owner.beginGesture (rp->index, false); dragging = false; };
                r.slider.onValueChange = [this, rp]
                {
                    if (syncing)
                        return;
                    const float v = static_cast<float> (rp->slider.getValue());
                    if (dragging)
                        owner.setParam (rp->index, v, false);
                    else
                    {
                        owner.beginGesture (rp->index, true);
                        owner.setParam (rp->index, v, false);
                        owner.beginGesture (rp->index, false);
                    }
                };
            }
        }

        void repoint()
        {
            for (auto& r : rows)
                if (r->offset >= 0)
                    r->index = fp::bandParam (band, r->offset);
            sync();
        }

        void sync()
        {
            syncing = true;
            for (auto& r : rows)
            {
                const float v = owner.param (r->index);
                if (r->isChoice) r->combo.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
                else if (r->isToggle) r->toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
                else if (! r->slider.isMouseButtonDown()) r->slider.setValue (static_cast<double> (v), juce::dontSendNotification);
            }
            syncing = false;
        }

        void timerCallback() override { sync(); }
        void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::md);
            bandBox.setBounds (r.removeFromTop (30));
            r.removeFromTop (space::sm);
            viewport.setBounds (r);
            const int rowH = 34, w = std::max (200, viewport.getMaximumVisibleWidth());
            int y = 0;
            for (auto& row : rows)
            {
                if (row->offset == 0)
                    y += 10;
                row->label.setBounds (0, y, 160, rowH - 4);
                const juce::Rectangle<int> c (166, y, std::max (80, w - 170), rowH - 4);
                row->combo.setBounds (c);
                row->toggle.setBounds (c);
                row->slider.setBounds (c);
                y += rowH;
            }
            content.setSize (w, y + 8);
        }

        MrFabPiView& owner;
        int band = 0;
        juce::ComboBox bandBox;
        juce::Viewport viewport;
        juce::Component content;
        std::vector<std::unique_ptr<Row>> rows;
        bool syncing = false, dragging = false;
    };

    // =========================================================================================
    // Docked v5.1 Selected-Band Inspector (Pill): fixed below the EQ graph so the curve stays clear.
    namespace
    {
        enum class PF
        {
            shape = 0, freq, gain, q, slope, place, dynRange, dynThresh, trigger,
            split, solo, spectral, extSc, bypass, remove,
            bandHeading, bandPrev, bandNext,
            freqReadout, gainReadout, qReadout, slopeReadout, dynReadout
        };

        [[nodiscard]] bool isDialField (PF f) noexcept
        {
            return f == PF::freq || f == PF::gain || f == PF::q || f == PF::slope || f == PF::dynRange;
        }
        [[nodiscard]] bool isReadoutField (PF f) noexcept
        {
            return f == PF::freqReadout || f == PF::gainReadout || f == PF::qReadout
                   || f == PF::slopeReadout || f == PF::dynReadout;
        }
        [[nodiscard]] PF dialForReadout (PF f) noexcept
        {
            switch (f)
            {
                case PF::freqReadout:  return PF::freq;
                case PF::gainReadout:  return PF::gain;
                case PF::qReadout:     return PF::q;
                case PF::slopeReadout: return PF::slope;
                case PF::dynReadout:   return PF::dynRange;
                default: return f;
            }
        }
        [[nodiscard]] bool isNumberField (PF f) noexcept
        {
            return isDialField (f) || f == PF::dynThresh;
        }
        [[nodiscard]] bool isMenuField (PF f) noexcept { return f == PF::shape || f == PF::place; }
    }

    struct MrFabPiView::Pill final : public juce::Component, public Scaled
    {
        static constexpr float W = 936.0f;
        struct Region { PF f; juce::Rectangle<float> r; };

        explicit Pill (MrFabPiView& o) : owner (o)
        {
            setOpaque (false);
            setTitle ("Selected band inspector");
            setWantsKeyboardFocus (false);
            rebuildRegions (129.0f);
        }

        void rebuildRegions (float h)
        {
            inspH = h;
            const bool compactH = h < 116.0f;
            regions.clear();
            // Left identity + cycle + Shape / Placement dropdowns (local coordinates inside 936 x inspH card)
            const float headY = compactH ? 6.0f : 9.0f;
            regions.push_back ({ PF::bandHeading, { 11.0f, headY, 82.0f, 26.0f } });
            regions.push_back ({ PF::bandPrev,    { 95.0f, headY, 26.0f, 26.0f } });
            regions.push_back ({ PF::bandNext,    { 122.0f, headY, 26.0f, 26.0f } });
            const float dropY1 = compactH ? 36.0f : 41.0f;
            const float dropH  = compactH ? 28.0f : 32.0f;
            const float dropY2 = dropY1 + dropH + (compactH ? 5.0f : 8.0f);
            regions.push_back ({ PF::shape, { 13.0f, dropY1, 140.0f, dropH } });
            regions.push_back ({ PF::place, { 13.0f, dropY2, 140.0f, dropH } });

            // 5 rotary dials + recessed value pills (local x centers = 205, 302, 399, 496, 593)
            const std::array<std::pair<PF, PF>, 5> dialPairs {{
                { PF::freq, PF::freqReadout },
                { PF::gain, PF::gainReadout },
                { PF::q, PF::qReadout },
                { PF::slope, PF::slopeReadout },
                { PF::dynRange, PF::dynReadout } }};
            const float dialTop = compactH ? 18.0f : 26.0f;
            const float dialH   = compactH ? 52.0f : 64.0f;
            const float readY   = compactH ? 74.0f : 94.0f;
            const float readH   = compactH ? 21.0f : 22.0f;
            for (size_t i = 0; i < 5; ++i)
            {
                const float cx = 205.0f + static_cast<float> (i) * 97.0f;
                regions.push_back ({ dialPairs[i].first,  { cx - 36.0f, dialTop, 72.0f, dialH } });
                regions.push_back ({ dialPairs[i].second, { cx - 39.0f, readY,   78.0f, readH } });
            }

            // Right 8 action buttons (local x starts at 657)
            const float bRowH = compactH ? 25.0f : 29.0f;
            const float bGap  = compactH ? 6.0f : 7.0f;
            const float by1   = compactH ? 8.0f : 14.0f;
            const float by2   = by1 + bRowH + bGap;
            const float by3   = by2 + bRowH + bGap;
            regions.push_back ({ PF::solo,      { 657.0f, by1, 58.0f, bRowH } });
            regions.push_back ({ PF::split,     { 720.0f, by1, 63.0f, bRowH } });
            regions.push_back ({ PF::bypass,    { 788.0f, by1, 69.0f, bRowH } });
            regions.push_back ({ PF::remove,    { 862.0f, by1, 62.0f, bRowH } });
            regions.push_back ({ PF::trigger,   { 657.0f, by2, 126.0f, bRowH } });
            regions.push_back ({ PF::dynThresh, { 788.0f, by2, 136.0f, bRowH } });
            regions.push_back ({ PF::spectral,  { 657.0f, by3, 126.0f, bRowH } });
            regions.push_back ({ PF::extSc,     { 788.0f, by3, 136.0f, bRowH } });
        }

        [[nodiscard]] int band() const noexcept { return owner.selBand; }

        [[nodiscard]] bool enabledField (PF f) const
        {
            const int b = band();
            if (b < 0)
                return false;
            const PF base = isReadoutField (f) ? dialForReadout (f) : f;
            const auto shape = static_cast<fp::Shape> (juce::jlimit (0, 9, juce::roundToInt (owner.bandValue (b, fp::bShape))));
            const bool gainShape = shape == fp::Shape::bell || shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf
                                   || shape == fp::Shape::tiltShelf || shape == fp::Shape::flatTilt;
            const bool specShape = shape == fp::Shape::bell || shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf;
            switch (base)
            {
                case PF::gain: return gainShape;
                case PF::dynRange: case PF::dynThresh: case PF::trigger: case PF::extSc: return gainShape;
                case PF::spectral: return specShape;
                case PF::q: return shape != fp::Shape::flatTilt && owner.bandValue (b, fp::bSlope) > 6.5f;
                case PF::slope: return shape != fp::Shape::flatTilt;
                default: return true;
            }
        }

        [[nodiscard]] juce::String valueText (PF f) const
        {
            const int b = band();
            if (b < 0)
                return {};
            using namespace fp;
            const auto shape = static_cast<Shape> (juce::jlimit (0, 9, juce::roundToInt (owner.bandValue (b, bShape))));
            switch (f)
            {
                case PF::shape: return kShapeNames[static_cast<size_t> (shape)];
                case PF::freq:  return formatHz (owner.bandValue (b, bFreq));
                case PF::gain:  return formatDb (owner.bandValue (b, bGain)) + " dB";
                case PF::q:     return juce::String (owner.bandValue (b, bQ), 2);
                case PF::slope:
                {
                    const float s = effectiveSlope (shape, owner.bandValue (b, bSlope));
                    if (s >= brickwallSlope && (shape == Shape::lowCut || shape == Shape::highCut))
                        return "Brickwall";
                    return juce::String (juce::roundToInt (s)) + " dB/oct";
                }
                case PF::place: return kPlaceNames[static_cast<size_t> (juce::jlimit (0, 11, juce::roundToInt (owner.bandValue (b, bPlace))))];
                case PF::dynRange:
                {
                    const float v = owner.bandValue (b, bDynRange);
                    return formatDb (v) + " dB";
                }
                case PF::dynThresh:
                    return owner.bandValue (b, bDynThresh) > 0.5f
                               ? juce::String ("Auto")
                               : (formatDb (owner.bandValue (b, bDynThresh), 1) + " dB");
                case PF::trigger:
                    return owner.bandValue (b, bDynTrigger) > 0.5f ? "Free" : "Band";
                default: return {};
            }
        }

        [[nodiscard]] bool toggleState (PF f) const
        {
            const int b = band();
            if (b < 0)
                return false;
            using namespace fp;
            switch (f)
            {
                case PF::solo:     return juce::roundToInt (owner.param (soloBandIndex)) == b;
                case PF::spectral: return owner.bandValue (b, bSpectral) > 0.5f;
                case PF::extSc:    return owner.bandValue (b, bDynExtSc) > 0.5f;
                case PF::bypass:   return juce::roundToInt (owner.bandValue (b, bEnabled)) == 2;
                case PF::trigger:  return owner.bandValue (b, bDynTrigger) > 0.5f;
                default: return false;
            }
        }

        [[nodiscard]] float normalizedDial (PF f) const
        {
            const int b = band();
            if (b < 0)
                return 0.0f;
            const int idx = fp::bandParam (b, offsetOf (f));
            const auto* sp = specAt (idx);
            if (sp == nullptr)
                return 0.0f;
            const double v = static_cast<double> (owner.param (idx));
            if (sp->logarithmic && sp->min > 0.0f)
                return static_cast<float> (juce::jlimit (0.0, 1.0, std::log (std::max (1e-6, v) / sp->min) / std::log (static_cast<double> (sp->max) / sp->min)));
            return static_cast<float> (juce::jlimit (0.0, 1.0, (v - sp->min) / std::max (1e-6, static_cast<double> (sp->max - sp->min))));
        }

        void drawDial (juce::Graphics& g, PF f, float cx, float cy, float r, const juce::String& label,
                       const juce::Rectangle<float>& readoutBox, juce::Colour arcCol, bool bipolar, bool enabled)
        {
            const bool dark = currentLook().dark;
            const auto shade = dark ? colour::canvas : colour::lineStrong;
            const auto ringTrack = controlBorderColour();
            const float u = normalizedDial (f);
            const float angDeg = -135.0f + 270.0f * u;
            const float startDeg = bipolar ? 0.0f : -135.0f;
            const auto drawCol = enabled ? arcCol : colour::textFaint;

            // Title above dial
            g.setColour (enabled ? colour::text : colour::textDim);
            drawFit (g, label, { cx - 44.0f, cy - r - 20.0f, 88.0f, 15.0f }, juce::Justification::centred, 12.0f, Weight::semibold, ui, 7.5f);

            // 13 perimeter tick marks (-135..+135 deg every 22.5 deg)
            for (int j = 0; j <= 12; ++j)
            {
                const float deg = -135.0f + static_cast<float> (j) * 22.5f;
                const auto p1 = polarDeg (cx, cy, r + 3.5f, deg);
                const auto p2 = polarDeg (cx, cy, r + 6.0f, deg);
                g.setColour (ringTrack.withAlpha (enabled ? 0.90f : 0.40f));
                g.drawLine (p1.x, p1.y, p2.x, p2.y, 1.15f);
            }

            // Soft shadow below knob
            {
                const float shR = r + 3.5f;
                juce::ColourGradient sh (shade.withAlpha (dark ? 0.85f : 0.25f), cx, cy + 4.0f,
                                         shade.withAlpha (0.0f), cx + shR, cy + 4.0f, true);
                g.setGradientFill (sh);
                g.fillEllipse (cx - shR, cy + 4.0f - shR, shR * 2.0f, shR * 2.0f);
            }

            // Track arc
            {
                juce::Path tr;
                tr.addCentredArc (cx, cy, r, r, 0.0f, -135.0f * (kPi / 180.0f), 135.0f * (kPi / 180.0f), true);
                g.setColour (ringTrack);
                g.strokePath (tr, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Active value arc + tip dot
            if (std::abs (angDeg - startDeg) > 0.5f && enabled)
            {
                const float a0 = std::min (startDeg, angDeg) * (kPi / 180.0f);
                const float a1 = std::max (startDeg, angDeg) * (kPi / 180.0f);
                juce::Path va;
                va.addCentredArc (cx, cy, r, r, 0.0f, a0, a1, true);
                g.setColour (drawCol);
                g.strokePath (va, juce::PathStrokeType (3.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // Machined metallic bevel + domed face
            const float faceR = std::max (8.0f, r - 4.0f);
            {
                juce::ColourGradient bevel (colour::controlHover.interpolatedWith (colour::text, dark ? 0.32f : 0.16f),
                                            cx, cy - faceR,
                                            colour::control.interpolatedWith (shade, 0.55f),
                                            cx, cy + faceR, false);
                g.setGradientFill (bevel);
                g.fillEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f);
                const float innerR = std::max (6.0f, faceR - 1.5f);
                juce::ColourGradient face (colour::controlHover.interpolatedWith (colour::text, dark ? 0.12f : 0.06f),
                                           cx - innerR * 0.15f, cy - innerR * 0.35f,
                                           colour::control.interpolatedWith (shade, 0.42f),
                                           cx, cy + innerR, true);
                g.setGradientFill (face);
                g.fillEllipse (cx - innerR, cy - innerR, innerR * 2.0f, innerR * 2.0f);
            }

            // Pointer needle
            {
                const auto p1 = polarDeg (cx, cy, faceR * 0.45f, angDeg);
                const auto p2 = polarDeg (cx, cy, faceR * 0.84f, angDeg);
                g.setColour (enabled ? colour::text : colour::textDim);
                g.drawLine (p1.x, p1.y, p2.x, p2.y, 2.4f);
            }

            // Tip dot on arc
            {
                const auto tip = polarDeg (cx, cy, r, angDeg);
                g.setColour (drawCol);
                g.fillEllipse (tip.x - 2.6f, tip.y - 2.6f, 5.2f, 5.2f);
            }

            // Recessed value pill below dial
            const bool hotR = hoverAny && (hoverField == f || (isReadoutField (hoverField) && dialForReadout (hoverField) == f));
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (readoutBox, 5.0f);
            g.setColour ((draggingField == f || hotR) ? colour::accent : cardBorderColour());
            g.drawRoundedRectangle (readoutBox.reduced (0.5f), 5.0f, draggingField == f ? 1.5f : 1.0f);

            const auto textCol = enabled ? (contrastOf (arcCol, colour::canvas) >= 4.5 ? arcCol : hiText (! owner.bypassed, colour::canvas))
                                         : colour::textFaint;
            g.setColour (textCol);
            drawFit (g, valueText (f), readoutBox.reduced (3.0f, 0.0f), juce::Justification::centred, 11.4f, Weight::semibold, ui, 7.2f, true);
        }

        void paint (juce::Graphics& g) override
        {
            g.addTransform (juce::AffineTransform::scale (ui));
            const juce::Rectangle<float> card (0.5f, 0.5f, W - 1.0f, inspH - 1.0f);
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, 10.0f);
            g.setColour (cardBorderColour());
            g.drawRoundedRectangle (card, 10.0f, 1.0f);

            const int b = band();
            if (b < 0 || ! owner.bandExists (b))
            {
                g.setColour (colour::text);
                drawFit (g, "Double-click the graph to add a band", { 24.0f, inspH * 0.25f, W - 48.0f, 26.0f },
                         juce::Justification::centred, 16.5f, Weight::semibold, ui, 9.0f);
                g.setColour (colour::textDim);
                drawFit (g, "Choose EQ Sketch to draw a curve, Grab to tame a peak, or click + Band.",
                         { 24.0f, inspH * 0.54f, W - 48.0f, 22.0f }, juce::Justification::centred, 12.8f, Weight::medium, ui, 8.0f);
                return;
            }

            const bool on = ! owner.bypassed;
            const bool compactH = inspH < 116.0f;
            const auto bandCol = fabBandColour (b);
            const auto accentCol = hiText (on, colour::panel);

            // Band heading + color badge + < > cycle chevrons
            const float headCy = compactH ? 19.0f : 23.0f;
            g.setColour (bandCol);
            g.fillEllipse (14.0f, headCy - 10.0f, 20.0f, 20.0f);
            g.setColour (textOnColour (bandCol));
            drawFit (g, juce::String (b + 1), { 14.0f, headCy - 10.0f, 20.0f, 20.0f }, juce::Justification::centred, 10.8f, Weight::semibold, ui, 6.5f, true);
            g.setColour (colour::text);
            drawFit (g, "Band " + juce::String (b + 1), { 42.0f, headCy - 11.0f, 54.0f, 22.0f }, juce::Justification::centredLeft, 13.8f, Weight::semibold, ui, 8.0f);

            const bool multi = owner.occupiedBandCount() > 1;
            const auto chevCol = multi ? colour::textDim : colour::textFaint;
            tabler::draw (g, tabler::Icon::chevronLeft, { 101.0f, headCy - 7.5f, 15.0f, 15.0f }, chevCol, 1.8f);
            tabler::draw (g, tabler::Icon::chevronRight, { 128.0f, headCy - 7.5f, 15.0f, 15.0f }, chevCol, 1.8f);

            // Shape and Placement dropdowns
            for (const auto& rg : regions)
            {
                if (rg.f != PF::shape && rg.f != PF::place)
                    continue;
                const bool hot = hoverAny && hoverField == rg.f;
                g.setColour (hot ? colour::controlHover : colour::control);
                g.fillRoundedRectangle (rg.r, 6.0f);
                g.setColour (hot ? colour::lineStrong : cardBorderColour());
                g.drawRoundedRectangle (rg.r.reduced (0.5f), 6.0f, 1.0f);
                g.setColour (colour::text);
                drawFit (g, valueText (rg.f), rg.r.withTrimmedLeft (10.0f).withTrimmedRight (24.0f),
                         juce::Justification::centredLeft, 12.4f, Weight::semibold, ui, 7.8f);
                drawChevronDown (g, rg.r.getRight() - 13.0f, rg.r.getCentreY(), 3.6f, colour::textDim);
            }

            // 5 machined v5.1 rotary dials
            const float dialCy = compactH ? 47.0f : 62.0f;
            const float dialR  = compactH ? 19.0f : 25.0f;
            const auto dynCol  = currentLook().dark
                                     ? colour::accent.interpolatedWith (bandCol, 0.72f)
                                     : colour::onContent.interpolatedWith (bandCol, 0.55f);
            const std::array<std::tuple<PF, PF, const char*, bool, juce::Colour>, 5> dials {{
                { PF::freq,     PF::freqReadout,  "Frequency", false, on ? colour::accent : colour::textDim },
                { PF::gain,     PF::gainReadout,  "Gain",      true,  on ? colour::accent : colour::textDim },
                { PF::q,        PF::qReadout,     "Q",         false, on ? colour::accent : colour::textDim },
                { PF::slope,    PF::slopeReadout, "Slope",     false, on ? colour::accent : colour::textDim },
                { PF::dynRange, PF::dynReadout,   "Dyn range", true,  on ? dynCol : colour::textDim } }};

            for (size_t i = 0; i < dials.size(); ++i)
            {
                const auto& [df, rf, lbl, bipolar, col] = dials[i];
                const float cx = 205.0f + static_cast<float> (i) * 97.0f;
                juce::Rectangle<float> rbox (cx - 39.0f, compactH ? 74.0f : 94.0f, 78.0f, compactH ? 21.0f : 22.0f);
                for (const auto& rg : regions)
                    if (rg.f == rf) { rbox = rg.r; break; }
                const bool en = enabledField (df) && ! (df == PF::dynRange && owner.areDynamicsSuspended());
                drawDial (g, df, cx, dialCy, dialR, lbl, rbox, col, bipolar, en);
            }

            // Right 8 action buttons
            for (const auto& rg : regions)
            {
                if (rg.f != PF::solo && rg.f != PF::split && rg.f != PF::bypass && rg.f != PF::remove
                    && rg.f != PF::trigger && rg.f != PF::dynThresh && rg.f != PF::spectral && rg.f != PF::extSc)
                    continue;
                const bool enabled = enabledField (rg.f);
                const bool hot = hoverAny && hoverField == rg.f && enabled;
                const bool active = (rg.f == PF::solo || rg.f == PF::bypass || rg.f == PF::spectral || rg.f == PF::extSc)
                                    && toggleState (rg.f);
                const bool dragThis = (draggingField != PF::remove && draggingField == rg.f);
                juce::Colour fill = active ? hiFill (on) : (hot ? colour::controlHover : colour::control);
                juce::Colour stroke = active ? fill
                                             : (hot ? (rg.f == PF::remove ? colour::danger : colour::lineStrong) : cardBorderColour());
                juce::Colour ink = active ? textOnColour (fill) : (enabled ? colour::text : colour::textFaint);
                g.setColour (fill);
                g.fillRoundedRectangle (rg.r, 6.0f);
                g.setColour (dragThis ? colour::accent : stroke);
                g.drawRoundedRectangle (rg.r.reduced (0.5f), 6.0f, dragThis ? 1.5f : 1.0f);

                juce::String label;
                switch (rg.f)
                {
                    case PF::solo:      label = "Solo"; break;
                    case PF::split:     label = "Split"; break;
                    case PF::bypass:    label = "Bypass"; break;
                    case PF::remove:    label = "Delete"; break;
                    case PF::trigger:   label = "Trig " + dotChar() + " " + valueText (PF::trigger); break;
                    case PF::dynThresh: label = "Thr " + dotChar() + " " + valueText (PF::dynThresh); break;
                    case PF::spectral:  label = "Spectral"; break;
                    case PF::extSc:     label = "Ext SC"; break;
                    default: break;
                }
                g.setColour (ink);
                drawFit (g, label, rg.r.reduced (4.0f, 0.0f), juce::Justification::centred, 11.8f, Weight::semibold, ui, 7.5f);
            }
            (void) accentCol;
        }

        [[nodiscard]] const Region* regionAt (juce::Point<float> p) const
        {
            for (const auto& rg : regions)
                if (rg.r.contains (p))
                    return &rg;
            return nullptr;
        }
        [[nodiscard]] juce::Point<float> toDesignLocal (juce::Point<float> p) const { return p / ui; }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const auto* rg = regionAt (toDesignLocal (e.position));
            const bool any = rg != nullptr;
            const PF nf = any ? rg->f : PF::remove;
            if (any != hoverAny || (any && nf != hoverField))
            {
                hoverAny = any;
                hoverField = nf;
                repaint();
            }
            setMouseCursor (any && isDialField (nf) ? juce::MouseCursor::UpDownResizeCursor
                                                    : (any ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor));
        }
        void mouseExit (const juce::MouseEvent&) override { hoverAny = false; hoverField = PF::remove; repaint(); }

        [[nodiscard]] float currentValue (PF f) const
        {
            using namespace fp;
            const int b = band();
            switch (f)
            {
                case PF::freq:      return owner.bandValue (b, bFreq);
                case PF::gain:      return owner.bandValue (b, bGain);
                case PF::q:         return owner.bandValue (b, bQ);
                case PF::slope:     return owner.bandValue (b, bSlope);
                case PF::dynRange:  return owner.bandValue (b, bDynRange);
                case PF::dynThresh: return owner.bandValue (b, bDynThresh);
                default: return 0.0f;
            }
        }

        void applyNumber (PF f, float v, bool checkpoint)
        {
            using namespace fp;
            const int b = band();
            if (b < 0)
                return;
            switch (f)
            {
                case PF::freq:      owner.setBandValue (b, bFreq, static_cast<float> (owner.snapFreq (v)), checkpoint); break;
                case PF::gain:      owner.setBandValue (b, bGain, v, checkpoint); break;
                case PF::q:         owner.setBandValue (b, bQ, v, checkpoint); break;
                case PF::slope:     owner.setBandValue (b, bSlope, v, checkpoint); break;
                case PF::dynRange:  owner.setBandValue (b, bDynRange, v, checkpoint); break;
                case PF::dynThresh: owner.setBandValue (b, bDynThresh, v, checkpoint); break;
                default: break;
            }
        }

        [[nodiscard]] static int offsetOf (PF f) noexcept
        {
            using namespace fp;
            switch (f)
            {
                case PF::freq: case PF::freqReadout:       return bFreq;
                case PF::gain: case PF::gainReadout:       return bGain;
                case PF::q: case PF::qReadout:             return bQ;
                case PF::slope: case PF::slopeReadout:     return bSlope;
                case PF::dynRange: case PF::dynReadout:    return bDynRange;
                case PF::dynThresh:                        return bDynThresh;
                case PF::shape:                            return bShape;
                case PF::place:                            return bPlace;
                case PF::trigger:                          return bDynTrigger;
                case PF::spectral:                         return bSpectral;
                case PF::extSc:                            return bDynExtSc;
                default: return bEnabled;
            }
        }

        [[nodiscard]] float dragValue (PF f, float start, float dyUp, bool fine) const
        {
            const float k = fine ? 0.12f : 1.0f;
            switch (f)
            {
                case PF::freq:      return std::clamp (start * std::pow (2.0f, dyUp * k / 48.0f), 10.0f, 30000.0f);
                case PF::gain:      return std::clamp (start + dyUp * k * 0.12f, -30.0f, 30.0f);
                case PF::q:         return std::clamp (start * std::pow (2.0f, dyUp * k / 40.0f), 0.025f, 40.0f);
                case PF::slope:     return std::clamp (start + dyUp * k * 0.5f, 0.0f, 97.0f);
                case PF::dynRange:  return std::clamp (start + dyUp * k * 0.12f, -30.0f, 30.0f);
                case PF::dynThresh: return std::clamp ((start > 0.5f ? -30.0f : start) + dyUp * k * 0.3f, -60.0f, 1.0f);
                default: return start;
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto* rg = regionAt (toDesignLocal (e.position));
            if (rg == nullptr || band() < 0 || ! owner.bandExists (band()))
                return;
            owner.grabKeyboardFocus();
            const PF f = rg->f;
            const int b = band();

            if (f == PF::bandHeading)
            {
                owner.openBandSettingsOverlay (b);
                return;
            }
            if (f == PF::bandPrev) { owner.cycleSelectedBand (-1); return; }
            if (f == PF::bandNext) { owner.cycleSelectedBand (1); return; }

            if (isReadoutField (f))
            {
                const PF df = dialForReadout (f);
                if (! enabledField (df))
                    return;
                const auto r = rg->r.transformedBy (juce::AffineTransform::scale (ui)).toNearestInt();
                owner.beginTextEntry (b, static_cast<int> (df), r.translated (getX(), getY()));
                return;
            }

            if (! enabledField (f) && f != PF::bypass && f != PF::remove && f != PF::split && f != PF::solo)
                return;

            if (owner.midiLearn && (isNumberField (f) || f == PF::spectral || f == PF::extSc))
            {
                owner.armActive = e.mods.isShiftDown();
                owner.midiArm (fp::bandParam (b, offsetOf (f)));
                return;
            }

            if (e.mods.isPopupMenu() && (f == PF::trigger || f == PF::dynThresh || f == PF::spectral))
            {
                owner.openDynamicsOverlay();
                return;
            }

            using namespace fp;
            if (isDialField (f))
            {
                draggingField = f;
                startY = e.position.y;
                startValue = currentValue (f);
                gestureOpen = false;
                repaint();
                return;
            }
            if (f == PF::dynThresh)
            {
                draggingField = f;
                startY = e.position.y;
                startValue = currentValue (f);
                gestureOpen = false;
                draggedThresh = false;
                repaint();
                return;
            }
            if (isMenuField (f))
            {
                juce::PopupMenu m;
                const int cur = juce::roundToInt (owner.bandValue (b, f == PF::shape ? bShape : bPlace));
                if (f == PF::shape)
                    for (int i = 0; i < 10; ++i) m.addItem (100 + i, kShapeNames[static_cast<size_t> (i)], true, i == cur);
                else
                    for (int i = 0; i < 12; ++i) m.addItem (200 + i, kPlaceNames[static_cast<size_t> (i)], true, i == cur);
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                                     .withTargetScreenArea (localAreaToGlobal (rg->r.transformedBy (juce::AffineTransform::scale (ui)).toNearestInt())),
                                 [safe = juce::Component::SafePointer<Pill> (this), b] (int r)
                                 {
                                     if (safe == nullptr || r == 0) return;
                                     if (r >= 200) safe->owner.setBandValue (b, bPlace, static_cast<float> (r - 200), true);
                                     else safe->owner.setBandValue (b, bShape, static_cast<float> (r - 100), true);
                                 });
                return;
            }

            switch (f)
            {
                case PF::trigger:  owner.setBandValue (b, bDynTrigger, owner.bandValue (b, bDynTrigger) > 0.5f ? 0.0f : 1.0f, true); break;
                case PF::split:    (void) owner.splitBand (b); break;
                case PF::solo:     owner.toggleSolo (b); break;
                case PF::spectral: owner.setBandValue (b, bSpectral, owner.bandValue (b, bSpectral) > 0.5f ? 0.0f : 1.0f, true); break;
                case PF::extSc:    owner.setBandValue (b, bDynExtSc, owner.bandValue (b, bDynExtSc) > 0.5f ? 0.0f : 1.0f, true); break;
                case PF::bypass:
                {
                    const bool becomingBypassed = juce::roundToInt (owner.bandValue (b, bEnabled)) != 2;
                    std::vector<std::pair<int, float>> ch { { fp::bandParam (b, bEnabled), becomingBypassed ? 2.0f : 1.0f } };
                    if (becomingBypassed && juce::roundToInt (owner.param (soloBandIndex)) == b)
                        ch.push_back ({ soloBandIndex, -1.0f });
                    owner.setParams (ch, true);
                    break;
                }
                case PF::remove: owner.removeBand (b); break;
                default: break;
            }
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (draggingField == PF::remove || ! isNumberField (draggingField) || band() < 0)
                return;
            const float dyUp = (startY - e.position.y) / ui;
            if (std::abs (dyUp) < 2.0f && ! gestureOpen)
                return;
            const float v = dragValue (draggingField, startValue, dyUp, e.mods.isShiftDown());
            if (! gestureOpen)
            {
                gestureOpen = true;
                if (draggingField == PF::dynThresh)
                    draggedThresh = true;
                owner.beginGesture (fp::bandParam (band(), offsetOf (draggingField)), true);
            }
            applyNumber (draggingField, v, false);
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            const bool clickThresh = (draggingField == PF::dynThresh && ! draggedThresh);
            if (gestureOpen && band() >= 0)
                owner.beginGesture (fp::bandParam (band(), offsetOf (draggingField)), false);
            gestureOpen = false;
            draggedThresh = false;
            draggingField = PF::remove;
            repaint();
            if (clickThresh)
                owner.openDynamicsOverlay();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto* rg = regionAt (toDesignLocal (e.position));
            if (rg == nullptr || band() < 0)
                return;
            if (isDialField (rg->f) && enabledField (rg->f))
            {
                const int idx = fp::bandParam (band(), offsetOf (rg->f));
                if (const auto* sp = specAt (idx))
                    applyNumber (rg->f, sp->defaultValue, true);
                return;
            }
            if (rg->f == PF::dynThresh)
            {
                owner.setBandValue (band(), fp::bDynThresh, 1.0f, true);
                return;
            }
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            const auto* rg = regionAt (toDesignLocal (e.position));
            if (rg == nullptr || band() < 0 || w.deltaY == 0.0f)
                return;
            const PF f = isReadoutField (rg->f) ? dialForReadout (rg->f) : rg->f;
            if (! isNumberField (f) || ! enabledField (f))
                return;
            const float dir = w.deltaY > 0.0f ? 1.0f : -1.0f;
            float v = currentValue (f);
            if (f == PF::freq) v *= std::pow (2.0f, dir / (e.mods.isShiftDown() ? 48.0f : 12.0f));
            else if (f == PF::gain) v += dir * (e.mods.isShiftDown() ? 0.1f : 0.5f);
            else if (f == PF::q) v *= std::pow (2.0f, dir * 0.1f);
            else if (f == PF::slope) v += dir * 6.0f;
            else if (f == PF::dynRange) v += dir * (e.mods.isShiftDown() ? 0.1f : 0.5f);
            else if (f == PF::dynThresh) v = (v > 0.5f ? -30.0f : v) + dir * 1.0f;
            owner.beginGesture (fp::bandParam (band(), offsetOf (f)), true);
            applyNumber (f, v, false);
            owner.beginGesture (fp::bandParam (band(), offsetOf (f)), false);
            repaint();
        }

        MrFabPiView& owner;
        float inspH = 129.0f;
        std::vector<Region> regions;
        PF hoverField = PF::remove, draggingField = PF::remove;
        bool hoverAny = false, gestureOpen = false, draggedThresh = false;
        float startY = 0.0f, startValue = 0.0f;
    };

    // =========================================================================================
    /** Instance List and EQ Match side panel (owner-contained over the left of the graph). */
    struct MrFabPiView::SidePanel final : public juce::Component, public Scaled
    {
        static constexpr float W = 266.0f;
        float panelH = 280.0f;
        enum class Kind { instances, match } kind = Kind::instances;

        explicit SidePanel (MrFabPiView& o) : owner (o)
        {
            setOpaque (false);
            setTitle ("Side panel");
            matchIn.fill (-120.0f);
            matchRef.fill (-120.0f);
        }

        std::vector<fp::InstanceInfo> list;
        std::uint64_t selfId = 0, refId = 0;
        int scroll = 0;
        std::array<float, kPts> collision {};
        bool collisionOn = false;

        std::array<float, kPts> matchIn {}, matchRef {};
        int inFrames = 0, refFrames = 0;
        bool learnIn = false, learnRef = false;
        int matchBands = 8;
        int refSource = 0;
        juce::String note;

        void refreshList()
        {
            list = fp::instances();
            if (const auto* fx = owner.studio.player().builtInEffect (owner.effectId))
                selfId = fp::instanceId (*fx);
            collisionOn = false;
            if (refId != 0 && refId != selfId)
                for (const auto& r : list)
                    if (r.id == refId)
                    {
                        fp::computeCollisions (owner.postDb.data(), r.postSpectrumDb.data(), kPts, collision.data());
                        collisionOn = true;
                    }
            repaint();
        }

        void tick()
        {
            if (kind != Kind::match)
                return;
            auto accumulate = [] (std::array<float, kPts>& acc, int& frames, const std::array<float, kPts>& src)
            {
                for (size_t i = 0; i < acc.size(); ++i)
                {
                    const float v = std::max (-120.0f, src[i]);
                    acc[i] = frames == 0 ? v : acc[i] + (v - acc[i]) / static_cast<float> (std::min (frames + 1, 400));
                }
                ++frames;
            };
            if (learnIn) accumulate (matchIn, inFrames, owner.preDb);
            if (learnRef)
            {
                if (refSource == 1) accumulate (matchRef, refFrames, owner.scDb);
                else if (refSource == 2)
                    for (const auto& r : list)
                        if (r.id == refId)
                            accumulate (matchRef, refFrames, r.postSpectrumDb);
            }
            if (learnIn || learnRef)
                repaint();
        }

        struct Hit { int id; juce::Rectangle<float> r; };
        std::vector<Hit> hits;
        enum
        {
            hitRow = 100, hitPin = 300,
            hitLearnIn = 1, hitSource = 2, hitLearnRef = 3, hitBandsMinus = 4, hitBandsPlus = 5,
            hitPreview = 6, hitCommit = 14, hitCancelPreview = 15,
            hitSave = 7, hitClear = 8, hitClose = 9, hitTabInst = 10, hitTabMatch = 11,
            hitScrollUp = 12, hitScrollDown = 13
        };

        void paintButton (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text, bool on, int id)
        {
            const juce::Colour fill = on ? hiFill (! owner.bypassed) : colour::control;
            g.setColour (fill);
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (on ? fill : cardBorderColour());
            g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
            g.setColour (on ? textOnColour (fill) : colour::text);
            drawFit (g, text, r.reduced (4.0f, 0.0f), juce::Justification::centred, 11.4f, Weight::semibold, ui, 7.2f);
            hits.push_back ({ id, r });
        }

        void paint (juce::Graphics& g) override
        {
            g.addTransform (juce::AffineTransform::scale (ui));
            hits.clear();
            const bool on = ! owner.bypassed;
            const auto bg = colour::panel;
            const juce::Rectangle<float> box (0.5f, 0.5f, W - 1.0f, panelH - 1.0f);
            g.setColour (bg.withAlpha (0.96f));
            g.fillRoundedRectangle (box, 10.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (box, 10.0f, 1.0f);

            paintButton (g, { 8.0f, 8.0f, 118.0f, 24.0f }, "Instance List", kind == Kind::instances, hitTabInst);
            paintButton (g, { 130.0f, 8.0f, 98.0f, 24.0f }, "EQ Match", kind == Kind::match, hitTabMatch);
            paintButton (g, { 234.0f, 8.0f, 24.0f, 24.0f }, timesChar(), false, hitClose);

            if (kind == Kind::instances)
                paintInstances (g);
            else
                paintMatch (g);
        }

        void paintInstances (juce::Graphics& g)
        {
            const bool on = ! owner.bypassed;
            g.setColour (colour::textDim);
            drawFit (g, juce::String (static_cast<int> (list.size())) + (list.size() == 1 ? " TRACK" : " TRACKS")
                            + " " + dotChar() + " click row for collision ref",
                     { 10.0f, 36.0f, W - 20.0f, 14.0f }, juce::Justification::centredLeft, 9.8f, Weight::semibold, ui, 7.0f);
            const float rowH = 50.0f;
            const int visible = std::max (2, static_cast<int> ((panelH - 76.0f) / (rowH + 4.0f)));
            const int first = juce::jlimit (0, std::max (0, static_cast<int> (list.size()) - visible), scroll);
            for (int i = 0; i < visible && first + i < static_cast<int> (list.size()); ++i)
            {
                const auto& inst = list[static_cast<size_t> (first + i)];
                const juce::Rectangle<float> r (10.0f, 54.0f + static_cast<float> (i) * (rowH + 4.0f), W - 20.0f, rowH);
                const bool self = inst.id == selfId, ref = inst.id == refId;
                g.setColour (self ? colour::raised : colour::canvas);
                g.fillRoundedRectangle (r, 7.0f);
                g.setColour (ref ? colour::warning : (self ? hiStroke (on, colour::raised) : cardBorderColour()));
                g.drawRoundedRectangle (r.reduced (0.5f), 7.0f, ref ? 1.5f : 1.0f);
                g.setColour (self ? hiFill (on) : colour::textDim);
                g.fillEllipse (r.getX() + 8.0f, r.getY() + 8.0f, 7.0f, 7.0f);
                g.setColour (colour::text);
                drawFit (g, juce::String::fromUTF8 (inst.label.c_str()) + (self ? " (this)" : ""),
                         { r.getX() + 20.0f, r.getY() + 3.0f, r.getWidth() - 86.0f, 16.0f },
                         juce::Justification::centredLeft, 11.5f, Weight::semibold, ui, 7.2f);
                g.setColour (colour::textDim);
                drawFit (g, juce::String (inst.bandsInUse) + " bands" + (inst.active ? "" : " bypassed"),
                         { r.getX() + 20.0f, r.getY() + 18.0f, r.getWidth() - 86.0f, 13.0f },
                         juce::Justification::centredLeft, 9.8f, Weight::medium, ui, 6.8f);
                juce::Path p;
                const float cx1 = r.getX() + 8.0f, cx2 = r.getRight() - 8.0f, cy = r.getBottom() - 10.0f, amp = 8.0f;
                const double rd = owner.rangeDb();
                for (int k = 0; k < kPts; ++k)
                {
                    const float x = cx1 + (cx2 - cx1) * static_cast<float> (k) / static_cast<float> (kPts - 1);
                    const float y = cy - static_cast<float> (juce::jlimit (-1.0, 1.0, inst.curveDb[static_cast<size_t> (k)] / rd)) * amp;
                    if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                g.setColour (colour::line);
                g.drawLine (cx1, cy, cx2, cy, 0.8f);
                g.setColour (self ? hiStroke (on, colour::raised) : colour::textDim);
                g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                if (! self)
                {
                    std::array<float, kPts> c {};
                    fp::computeCollisions (owner.postDb.data(), inst.postSpectrumDb.data(), kPts, c.data());
                    float sum = 0.0f;
                    for (float v : c) sum += v;
                    if (sum / static_cast<float> (kPts) > 0.06f)
                    {
                        const juce::Rectangle<float> badge (r.getRight() - 56.0f, r.getY() + 5.0f, 48.0f, 16.0f);
                        g.setColour (colour::warning);
                        g.fillRoundedRectangle (badge, 4.0f);
                        g.setColour (textOnColour (colour::warning));
                        drawFit (g, "MASK", badge, juce::Justification::centred, 9.5f, Weight::semibold, ui, 6.5f);
                    }
                }
                hits.push_back ({ hitRow + first + i, r });
            }
            if (list.empty())
            {
                g.setColour (colour::textDim);
                drawFit (g, "No other Mr. Fab-pi instances are open.", { 10.0f, 66.0f, W - 20.0f, 20.0f },
                         juce::Justification::centredLeft, 11.5f, Weight::medium, ui, 7.5f);
            }
            if (static_cast<int> (list.size()) > visible)
            {
                paintButton (g, { 10.0f, panelH - 30.0f, 58.0f, 22.0f }, "Up", false, hitScrollUp);
                paintButton (g, { 74.0f, panelH - 30.0f, 58.0f, 22.0f }, "Down", false, hitScrollDown);
            }
        }

        void paintMatch (juce::Graphics& g)
        {
            const bool on = ! owner.bypassed;
            const bool hasPrev = owner.hasEqMatchPreview();
            paintButton (g, { 10.0f, 38.0f, 246.0f, 24.0f },
                         learnIn ? "Learning input... (" + juce::String (inFrames) + ")" : (inFrames > 0 ? "Input learned (re-learn)" : "1. Learn input"),
                         learnIn, hitLearnIn);
            const char* srcNames[] { "Saved reference", "Side-chain", "Instance" };
            paintButton (g, { 10.0f, 66.0f, 246.0f, 24.0f }, "2. Ref: " + juce::String (srcNames[refSource]), false, hitSource);
            if (refSource == 0)
            {
                g.setColour (colour::textDim);
                drawFit (g, owner.hasSavedRef ? "Saved reference ready." : "Learn ref & press Save.",
                         { 12.0f, 94.0f, 242.0f, 18.0f }, juce::Justification::centredLeft, 10.2f, Weight::medium, ui, 7.0f);
            }
            else
            {
                paintButton (g, { 10.0f, 94.0f, 246.0f, 24.0f },
                             learnRef ? "Learning ref... (" + juce::String (refFrames) + ")" : (refFrames > 0 ? "Ref learned (re-learn)" : "Learn reference"),
                             learnRef, hitLearnRef);
            }

            g.setColour (colour::text);
            drawFit (g, "Bands", { 12.0f, 122.0f, 80.0f, 22.0f }, juce::Justification::centredLeft, 11.4f, Weight::semibold, ui, 7.2f);
            paintButton (g, { 150.0f, 122.0f, 26.0f, 22.0f }, minusChar(), false, hitBandsMinus);
            g.setColour (hiText (on, colour::panel));
            drawFit (g, juce::String (matchBands), { 178.0f, 122.0f, 34.0f, 22.0f }, juce::Justification::centred, 12.5f, Weight::semibold, ui, 7.5f, true);
            paintButton (g, { 214.0f, 122.0f, 26.0f, 22.0f }, "+", false, hitBandsPlus);

            if (! hasPrev)
            {
                paintButton (g, { 10.0f, 150.0f, 246.0f, 26.0f }, "3. Preview match", false, hitPreview);
            }
            else
            {
                paintButton (g, { 10.0f, 150.0f, 120.0f, 26.0f }, "Commit (" + juce::String (static_cast<int> (owner.pendingMatchBands.size())) + ")", true, hitCommit);
                paintButton (g, { 136.0f, 150.0f, 120.0f, 26.0f }, "Cancel preview", false, hitCancelPreview);
            }
            paintButton (g, { 10.0f, 180.0f, 120.0f, 24.0f }, "Save ref", false, hitSave);
            paintButton (g, { 136.0f, 180.0f, 120.0f, 24.0f }, "Clear", false, hitClear);

            const float pvH = std::max (36.0f, panelH - 220.0f);
            const juce::Rectangle<float> pv (10.0f, 210.0f, 246.0f, pvH);
            g.setColour (plotWellBg());
            g.fillRoundedRectangle (pv, 6.0f);
            g.setColour (cardBorderColour());
            g.drawRoundedRectangle (pv.reduced (0.5f), 6.0f, 1.0f);
            g.drawLine (pv.getX() + 6.0f, pv.getCentreY(), pv.getRight() - 6.0f, pv.getCentreY(), 0.9f);
            if (inFrames > 0 && (refFrames > 0 || (refSource == 0 && owner.hasSavedRef)))
            {
                const auto& ref = refSource == 0 ? owner.savedRef : matchRef;
                juce::Path p;
                for (int k = 0; k < kPts; ++k)
                {
                    const float d = juce::jlimit (-18.0f, 18.0f, ref[static_cast<size_t> (k)] - matchIn[static_cast<size_t> (k)]);
                    const float x = pv.getX() + 6.0f + (pv.getWidth() - 12.0f) * static_cast<float> (k) / static_cast<float> (kPts - 1);
                    const float y = pv.getCentreY() - d / 18.0f * (pv.getHeight() * 0.5f - 6.0f);
                    if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                g.setColour (sumGoldColour (on));
                g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            else
            {
                g.setColour (plotAxisInk());
                drawFit (g, note.isNotEmpty() ? note : juce::String ("Ref minus input preview"),
                         pv.reduced (8.0f, 0.0f), juce::Justification::centredLeft, 10.5f, Weight::medium, ui, 7.0f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto p = e.position / ui;
            for (const auto& h : hits)
                if (h.r.contains (p))
                {
                    act (h.id);
                    return;
                }
        }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
        {
            if (kind == Kind::instances && w.deltaY != 0.0f)
            {
                scroll = juce::jlimit (0, std::max (0, static_cast<int> (list.size()) - 4), scroll + (w.deltaY > 0.0f ? -1 : 1));
                repaint();
            }
        }

        void act (int id)
        {
            if (id >= hitRow && id < hitPin)
            {
                const auto idx = static_cast<size_t> (id - hitRow);
                if (idx < list.size())
                {
                    refId = refId == list[idx].id ? 0 : list[idx].id;
                    refreshList();
                    owner.repaint();
                }
                return;
            }
            switch (id)
            {
                case hitClose: owner.setInstanceListVisible (false); owner.setMatchPanelVisible (false); return;
                case hitTabInst: owner.setInstanceListVisible (true); return;
                case hitTabMatch: owner.setMatchPanelVisible (true); return;
                case hitScrollUp: scroll = std::max (0, scroll - 1); break;
                case hitScrollDown: scroll = std::min (std::max (0, static_cast<int> (list.size()) - 4), scroll + 1); break;
                case hitLearnIn: learnIn = ! learnIn; if (learnIn) inFrames = 0; break;
                case hitLearnRef: learnRef = ! learnRef; if (learnRef) refFrames = 0; break;
                case hitSource:
                {
                    juce::PopupMenu m;
                    m.addItem (1, "Saved reference", true, refSource == 0);
                    m.addItem (2, "Side-chain input", true, refSource == 1);
                    m.addSeparator();
                    for (size_t i = 0; i < list.size(); ++i)
                        if (list[i].id != selfId)
                            m.addItem (10 + static_cast<int> (i), "Instance: " + juce::String::fromUTF8 (list[i].label.c_str()),
                                       true, refSource == 2 && refId == list[i].id);
                    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                                     [safe = juce::Component::SafePointer<SidePanel> (this)] (int r)
                                     {
                                         if (safe == nullptr || r == 0) return;
                                         if (r == 1) safe->refSource = 0;
                                         else if (r == 2) safe->refSource = 1;
                                         else if (r >= 10 && static_cast<size_t> (r - 10) < safe->list.size())
                                         {
                                             safe->refSource = 2;
                                             safe->refId = safe->list[static_cast<size_t> (r - 10)].id;
                                         }
                                         safe->learnRef = false;
                                         safe->refFrames = 0;
                                         safe->repaint();
                                     });
                    return;
                }
                case hitBandsMinus: matchBands = std::max (1, matchBands - 1); break;
                case hitBandsPlus:  matchBands = std::min (fp::bandCount, matchBands + 1); break;
                case hitSave:
                    if (refFrames > 0 && refSource != 0)
                    {
                        owner.savedRef = matchRef;
                        owner.hasSavedRef = true;
                        owner.storeState();
                        note = "Reference saved.";
                    }
                    else
                        note = "Learn a reference first.";
                    break;
                case hitClear:
                    owner.cancelEqMatchPreview();
                    owner.hasSavedRef = false;
                    inFrames = refFrames = 0;
                    learnIn = learnRef = false;
                    matchIn.fill (-120.0f);
                    matchRef.fill (-120.0f);
                    owner.storeState();
                    note = "Cleared.";
                    break;
                case hitPreview:
                {
                    const auto& ref = refSource == 0 ? owner.savedRef : matchRef;
                    if (inFrames == 0 || (refSource == 0 ? ! owner.hasSavedRef : refFrames == 0))
                    {
                        note = "Learn input & reference first.";
                        break;
                    }
                    const int n = owner.previewEqMatch (matchIn, ref, matchBands);
                    note = n > 0 ? ("Previewing " + juce::String (n) + " bands. Commit or Cancel.")
                                 : juce::String ("Spectra already match closely.");
                    break;
                }
                case hitCommit:
                {
                    const int written = owner.commitEqMatchPreview();
                    note = juce::String (written) + " bands committed.";
                    break;
                }
                case hitCancelPreview:
                    owner.cancelEqMatchPreview();
                    note = "Preview cancelled.";
                    break;
                default: break;
            }
            repaint();
        }

        MrFabPiView& owner;
    };

    // =========================================================================================
    float MrFabPiView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrFabPiDefaultScale, static_cast<double> (defaultScale));
        return (std::isfinite (saved) && saved > 0.0) ? clampScale (static_cast<float> (saved)) : defaultScale;
    }

    void MrFabPiView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrFabPiDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }

    void MrFabPiView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrFabPiDefaultScale);
        props.saveIfNeeded();
    }

    // -----------------------------------------------------------------------------------------
    MrFabPiView::MrFabPiView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        model = fp::createDetached();
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = sanitize (static_cast<int> (i), specAt (static_cast<int> (i)) != nullptr ? specAt (static_cast<int> (i))->defaultValue : 0.0f);
        preDb.fill (-120.0f);
        postDb.fill (-120.0f);
        scDb.fill (-120.0f);

        curveFreqs.resize (240);
        curveDb.assign (240, 0.0);
        for (size_t i = 0; i < curveFreqs.size(); ++i)
            curveFreqs[i] = 20.0 * std::pow (1000.0, static_cast<double> (i) / static_cast<double> (curveFreqs.size() - 1));
        for (int b = 0; b < fp::bandCount; ++b)
        {
            bandCurveDb[static_cast<size_t> (b)].assign (curveFreqs.size(), 0.0);
            bandDynCurveDb[static_cast<size_t> (b)].assign (curveFreqs.size(), 0.0);
        }

        {
            const auto env = juce::SystemStats::getEnvironmentVariable ("MS_REDUCED_MOTION", "0").trim().toLowerCase();
            bool envRm = env == "1" || env == "true" || env == "yes";
            if (! envRm)
            {
                juce::PropertiesFile props (setup::appSettingsOptions());
                envRm = props.getBoolValue (setup::key::reducedMotion, false);
            }
            reducedMotion = envRm;
        }

        using K = Btn::Kind;

        // Header controls
        prevBtn = std::make_unique<Btn> (*this, K::prev, juce::String(), "Previous Mr. Fab-pi preset");
        prevBtn->onClick = [this] { stepPreset (-1); };
        presetBtn = std::make_unique<Btn> (*this, K::presetField, "Init - Default", "Choose a Mr. Fab-pi preset (factory and user). * marks edited state");
        presetBtn->onClick = [this] { showPresetMenu(); };
        nextBtn = std::make_unique<Btn> (*this, K::next, juce::String(), "Next Mr. Fab-pi preset");
        nextBtn->onClick = [this] { stepPreset (1); };
        restoreBtn = std::make_unique<Btn> (*this, K::restore, juce::String(), "Restore current preset to its saved sound parameters", 7.0f);
        restoreBtn->onClick = [this] { restoreActivePreset(); };

        slotABtn = std::make_unique<Btn> (*this, K::abSlot, "A", "Compare bank A");
        slotABtn->onClick = [this] { switchAbSlot (0); };
        slotBBtn = std::make_unique<Btn> (*this, K::abSlot, "B", "Compare bank B");
        slotBBtn->onClick = [this] { switchAbSlot (1); };
        copyBtn = std::make_unique<Btn> (*this, K::copyBank, "A" + arrowChar() + "B", "Copy active bank to the other bank", 7.0f);
        copyBtn->onClick = [this] { copyAbSlot(); };
        powerBtn = std::make_unique<Btn> (*this, K::activeSwitch, "Active", "Active / Bypass: click-free 10 ms true bypass aligned to latency");
        powerBtn->onClick = [this] { togglePower(); };

        // Graph toolbar controls
        sketchBtn = std::make_unique<Btn> (*this, K::toolbarToggle, "EQ Sketch", "EQ Sketch: draw left to right, backtrack to erase, release to fit bands");
        sketchBtn->onClick = [this] { setSketchMode (! sketchMode); };
        grabBtn = std::make_unique<Btn> (*this, K::toolbarToggle, "Grab", "Spectrum Grab: freeze peaks and click or drag a peak to create a corrective band");
        grabBtn->onClick = [this] { setGrabMode (! grabMode); };
        pianoBtn = std::make_unique<Btn> (*this, K::toolbarToggle, "Piano", "Piano display A0 - C8: click a key to set frequency; dragging snaps to notes");
        pianoBtn->onClick = [this] { setChoice (fp::pianoVisibleIndex, param (fp::pianoVisibleIndex) >= 0.5f ? 0.0f : 1.0f); };
        addBandBtn = std::make_unique<Btn> (*this, K::toolbarToggle, "+ Band", "Add a new Bell band at 1 kHz (up to 24 bands)");
        addBandBtn->onClick = [this] { (void) addBandAt (1000.0, 0.0, true, 0); };

        preBtn = std::make_unique<Btn> (*this, K::analyzerDot, "Pre", "Toggle Pre (input) spectrum trace. Right-click for resolution & tilt");
        preBtn->dotIndex = 0;
        preBtn->onClick = [this] { setChoice (fp::analyzerPreIndex, param (fp::analyzerPreIndex) >= 0.5f ? 0.0f : 1.0f); };
        preBtn->onRightClick = [this] { showAnalyzerMenu (*preBtn); };

        postBtn = std::make_unique<Btn> (*this, K::analyzerDot, "Post", "Toggle Post (output) spectrum trace. Right-click for resolution & tilt");
        postBtn->dotIndex = 1;
        postBtn->onClick = [this] { setChoice (fp::analyzerPostIndex, param (fp::analyzerPostIndex) >= 0.5f ? 0.0f : 1.0f); };
        postBtn->onRightClick = [this] { showAnalyzerMenu (*postBtn); };

        scBtn = std::make_unique<Btn> (*this, K::analyzerDot, "SC", "Toggle external Side-chain spectrum trace. Right-click for resolution & tilt");
        scBtn->dotIndex = 2;
        scBtn->onClick = [this] { setChoice (fp::analyzerScIndex, param (fp::analyzerScIndex) >= 0.5f ? 0.0f : 1.0f); };
        scBtn->onRightClick = [this] { showAnalyzerMenu (*scBtn); };

        holdBtn = std::make_unique<Btn> (*this, K::toolbarToggle, "Hold", "Freeze analyzer spectrum while controls and output meters stay live");
        holdBtn->onClick = [this] { setChoice (fp::analyzerFreezeIndex, param (fp::analyzerFreezeIndex) >= 0.5f ? 0.0f : 1.0f); };

        rangeBtn = std::make_unique<Btn> (*this, K::toolbarToggle, plusMinus() + "12 dB " + dropTri(), "Display range (+/-3, +/-6, +/-12, +/-30 dB) and analyzer resolution/tilt");
        rangeBtn->onClick = [this] { showRangeMenu(); };

        // Processing strip controls
        modeBtn = std::make_unique<Btn> (*this, K::stripDropdown, "Natural", "Processing mode (Zero Latency, Natural Phase, Linear Phase) and live latency");
        modeBtn->highlightedAccent = true;
        modeBtn->onClick = [this] { showModeMenu(); };

        charBtn = std::make_unique<Btn> (*this, K::stripDropdown, "Clean", "Character: Clean, Subtle or Warm");
        charBtn->onClick = [this] { showCharacterMenu(); };

        outBtn = std::make_unique<Btn> (*this, K::stripDropdown, "100% " + dotChar() + " 0.0 dB", "Gain Scale, Output Gain, Pan, Pan Mode, Auto Gain, Phase Invert, Gain-Q and Layout");
        outBtn->onClick = [this] { showOutputMenu(); };

        instBtn = std::make_unique<Btn> (*this, K::stripButton, "Instances", "Instance List: all Mr. Fab-pi instances in this session with collision detection");
        instBtn->onClick = [this] { setInstanceListVisible (! showInstances); };

        matchBtn = std::make_unique<Btn> (*this, K::stripButton, "EQ Match", "EQ Match: learn input and reference spectra, preview and commit corrective bands");
        matchBtn->onClick = [this] { setMatchPanelVisible (! showMatch); };

        midiBtn = std::make_unique<Btn> (*this, K::stripButton, "MIDI Learn", "MIDI Learn: click a band or control, then move a MIDI CC (Shift maps active band)");
        midiBtn->onClick = [this] { midiLearn = ! midiLearn; armedParam = -1; syncControls(); };

        controlsBtn = std::make_unique<Btn> (*this, K::stripButton, "All controls", "Open all 454 parameters in a scrollable list inside this editor");
        controlsBtn->onClick = [this] { openRackOverlay(); };

        fullBtn = std::make_unique<Btn> (*this, K::stripButton, "Full screen", "Toggle Full Screen (Escape restores the previous window size)");
        fullBtn->onClick = [this] { toggleFullScreen(); };

        // Footer controls
        controlsFootBtn = std::make_unique<Btn> (*this, K::footerPill, "Controls " + dotChar() + " 454", "Open all 454 parameters inside this editor");
        controlsFootBtn->leadingIcon = tabler::Icon::sliders;
        controlsFootBtn->hasLeadingIcon = true;
        controlsFootBtn->onClick = [this] { openRackOverlay(); };

        initBtn = std::make_unique<Btn> (*this, K::footerText, "Init", "Initialize current bank to flat Init - Default (separate from Restore)");
        initBtn->onClick = [this] { applyInit(); };

        saveBtn = std::make_unique<Btn> (*this, K::footerText, "Save", "Save current settings as a user preset");
        saveBtn->leadingIcon = tabler::Icon::download;
        saveBtn->hasLeadingIcon = true;
        saveBtn->onClick = [this] { openSavePresetOverlay(); };

        deletePresetBtn = std::make_unique<Btn> (*this, K::footerText, "Delete", "Delete active user preset (factory presets are protected)");
        deletePresetBtn->onClick = [this] { openDeletePresetOverlay(); };

        helpBtn = std::make_unique<Btn> (*this, K::footerText, "Help", "Open the Mr. Fab-pi walkthrough guide");
        helpBtn->leadingIcon = tabler::Icon::eye;
        helpBtn->hasLeadingIcon = true;
        helpBtn->onClick = [this] { openHelpOverlay(); };

        lookBtn = std::make_unique<Btn> (*this, K::footerLook, currentLook().name, "Switch Look across all 14 built-in and custom JSON Looks");
        lookBtn->leadingIcon = tabler::Icon::palette;
        lookBtn->hasLeadingIcon = true;
        lookBtn->onClick = [this] { openLookOverlay(); };

        undoBtn = std::make_unique<Btn> (*this, K::footerIcon, juce::String(), "Undo last edit");
        undoBtn->leadingIcon = tabler::Icon::undo;
        undoBtn->onClick = [this] { studio.undo(); };

        redoBtn = std::make_unique<Btn> (*this, K::footerIcon, juce::String(), "Redo last undone edit");
        redoBtn->leadingIcon = tabler::Icon::redo;
        redoBtn->onClick = [this] { studio.redo(); };

        sizeBtn = std::make_unique<Btn> (*this, K::footerZoom, "100%", "Scale 50% - 200%, Full Screen, or Set Current Size as Default");
        sizeBtn->onClick = [this] { showScaleMenu (*sizeBtn); };

        for (auto* b : { prevBtn.get(), presetBtn.get(), nextBtn.get(), restoreBtn.get(),
                         slotABtn.get(), slotBBtn.get(), copyBtn.get(), powerBtn.get(),
                         sketchBtn.get(), grabBtn.get(), pianoBtn.get(), addBandBtn.get(),
                         preBtn.get(), postBtn.get(), scBtn.get(), holdBtn.get(), rangeBtn.get(),
                         modeBtn.get(), charBtn.get(), outBtn.get(), instBtn.get(),
                         matchBtn.get(), midiBtn.get(), controlsBtn.get(), fullBtn.get(),
                         controlsFootBtn.get(), initBtn.get(), saveBtn.get(), deletePresetBtn.get(),
                         helpBtn.get(), lookBtn.get(), undoBtn.get(), redoBtn.get(), sizeBtn.get() })
            addAndMakeVisible (*b);

        pill = std::make_unique<Pill> (*this);
        addAndMakeVisible (*pill);
        side = std::make_unique<SidePanel> (*this);
        addChildComponent (*side);
        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        updateTimerState();
    }

    MrFabPiView::~MrFabPiView()
    {
        stopTimer();
        releaseActiveDragGestures();
        dismissTextEntry();
        closeOverlays();
        studio.removeListener (this);
    }

    void MrFabPiView::updateTimerState()
    {
        if (isVisible())
        {
            if (! isTimerRunning())
                startTimerHz (30);
        }
        else
        {
            stopTimer();
        }
    }

    void MrFabPiView::visibilityChanged()
    {
        updateTimerState();
    }

    model::Effect* MrFabPiView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrFabPiView::effect() const { return studio.project().findEffect (effectId); }

    int MrFabPiView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    double MrFabPiView::hostSampleRate() const noexcept
    {
        if (forcedSampleRate.has_value() && std::isfinite (*forcedSampleRate) && *forcedSampleRate >= 8000.0)
            return *forcedSampleRate;
        const double sr = studio.player().sampleRateInUse();
        return (std::isfinite (sr) && sr >= 8000.0) ? sr : 48000.0;
    }

    void MrFabPiView::setForcedSampleRateForTest (std::optional<double> sr)
    {
        forcedSampleRate = sr;
        curveDirty = true;
        syncModel();
        repaint();
    }

    void MrFabPiView::setSidechainAvailableForTest (std::optional<bool> available)
    {
        forcedSidechainAvailable = available;
        repaint();
    }

    bool MrFabPiView::areDynamicsSuspended() const noexcept
    {
        const int mode = juce::roundToInt (param (fp::processingModeIndex));
        const int res = juce::roundToInt (param (fp::linearResolutionIndex));
        return (mode == 2 && res >= 3) || lastTel.dynDisabledByResolution;
    }

    bool MrFabPiView::isSidechainMissing() const noexcept
    {
        bool scWanted = param (fp::analyzerScIndex) >= 0.5f;
        if (! scWanted)
        {
            for (int b = 0; b < fp::bandCount; ++b)
                if (bandOn (b) && bandValue (b, fp::bDynExtSc) >= 0.5f)
                {
                    scWanted = true;
                    break;
                }
        }
        if (! scWanted)
            return false;
        if (forcedSidechainAvailable.has_value())
            return ! *forcedSidechainAvailable;
        if (previewActive)
            return false;
        const auto* e = effect();
        if (e != nullptr && e->sidechain >= 0)
            return false;
        float maxSc = -120.0f;
        for (float v : scDb)
            maxSc = std::max (maxSc, v);
        return maxSc <= -115.0f;
    }

    float MrFabPiView::param (int index) const noexcept
    {
        return index >= 0 && static_cast<size_t> (index) < values.size() ? values[static_cast<size_t> (index)] : 0.0f;
    }

    float MrFabPiView::bandValue (int band, int offset) const noexcept
    {
        if (band < 0 || band >= fp::bandCount || offset < 0 || offset >= fp::paramsPerBand)
            return 0.0f;
        return param (fp::bandParam (band, offset));
    }

    void MrFabPiView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrFabPiView::setParam (int index, float value, bool checkpoint)
    {
        setParams ({ { index, value } }, checkpoint);
    }

    void MrFabPiView::setParams (const std::vector<std::pair<int, float>>& changes, bool checkpoint)
    {
        if (changes.empty())
            return;
        std::vector<std::pair<std::string, float>> ids;
        ids.reserve (changes.size());
        for (const auto& [index, value] : changes)
        {
            const auto* sp = specAt (index);
            if (sp == nullptr)
                continue;
            const float v = sanitize (index, value);
            values[static_cast<size_t> (index)] = v;
            ids.push_back ({ std::string (std::string_view (sp->id)), v });
        }
        curveDirty = true;
        edit ([ids] (model::Effect& e) { for (const auto& [k, v] : ids) e.params[k] = v; }, checkpoint);
    }

    void MrFabPiView::setBandValue (int band, int offset, float value, bool checkpoint)
    {
        if (band < 0 || band >= fp::bandCount)
            return;
        setParam (fp::bandParam (band, offset), value, checkpoint);
    }

    void MrFabPiView::setChoice (int index, float value)
    {
        beginGesture (index, true);
        setParam (index, value, false);
        beginGesture (index, false);
    }

    void MrFabPiView::beginGesture (int index, bool begin)
    {
        const int ch = channel();
        const auto* sp = specAt (index);
        if (ch < 0 || sp == nullptr)
            return;
        studio.automationGesture (model::AutomationTarget::effectParam, ch, effectId, sp->id, begin);
    }

    void MrFabPiView::releaseActiveDragGestures()
    {
        if (drag == Drag::node && dragGesture && dragBand >= 0)
        {
            beginGesture (fp::bandParam (dragBand, fp::bFreq), false);
            beginGesture (fp::bandParam (dragBand, fp::bGain), false);
        }
        drag = Drag::none;
        dragGesture = false;
        dragBand = -1;
        if (pill != nullptr && pill->gestureOpen && pill->band() >= 0)
        {
            beginGesture (fp::bandParam (pill->band(), Pill::offsetOf (pill->draggingField)), false);
            pill->gestureOpen = false;
            pill->draggingField = PF::remove;
        }
    }

    void MrFabPiView::setReducedMotion (bool reduced) { reducedMotion = reduced; repaint(); }

    void MrFabPiView::setPreviewTelemetry (bool on)
    {
        previewActive = on;
        liveAudio = on;
        if (! on)
        {
            preDb.fill (-120.0f);
            postDb.fill (-120.0f);
            scDb.fill (-120.0f);
            meterL = meterR = holdL = holdR = 0.0f;
            peakHoldDbL = peakHoldDbR = -100.0f;
        }
        curveDirty = true;
        syncModel();
        repaint();
    }

    bool MrFabPiView::animating() const noexcept { return ! reducedMotion && ! previewActive && liveAudio && ! bypassed; }

    int MrFabPiView::occupiedBandCount() const noexcept
    {
        int n = 0;
        for (int b = 0; b < fp::bandCount; ++b)
            if (bandExists (b))
                ++n;
        return n;
    }

    void MrFabPiView::selectBand (int band)
    {
        selBand = (band >= 0 && band < fp::bandCount && bandExists (band)) ? band : -1;
        manualInspectPlace = -2;
        curveDirty = true;
        syncModel();
        layoutPill();
        repaint();
    }

    void MrFabPiView::cycleSelectedBand (int delta)
    {
        std::vector<int> active;
        for (int b = 0; b < fp::bandCount; ++b)
            if (bandExists (b))
                active.push_back (b);
        if (active.empty())
        {
            selectBand (-1);
            return;
        }
        const auto it = std::find (active.begin(), active.end(), selBand);
        if (it == active.end())
        {
            selectBand (delta >= 0 ? active.front() : active.back());
            return;
        }
        const int idx = static_cast<int> (std::distance (active.begin(), it));
        const int n = static_cast<int> (active.size());
        const int next = ((idx + delta) % n + n) % n;
        selectBand (active[static_cast<size_t> (next)]);
    }

    void MrFabPiView::setInstanceListVisible (bool visible)
    {
        showInstances = visible;
        if (visible) showMatch = false;
        side->kind = SidePanel::Kind::instances;
        side->setVisible (showInstances || showMatch);
        if (visible) side->refreshList();
        syncControls();
    }

    void MrFabPiView::setMatchPanelVisible (bool visible)
    {
        showMatch = visible;
        if (visible) showInstances = false;
        side->kind = SidePanel::Kind::match;
        side->setVisible (showInstances || showMatch);
        if (visible) side->refreshList();
        syncControls();
    }

    void MrFabPiView::setSketchMode (bool on)
    {
        sketchMode = on;
        if (sketchMode)
        {
            grabMode = false;
            dismissTextEntry();
        }
        sketchPts.clear();
        syncControls();
    }

    void MrFabPiView::setGrabMode (bool on)
    {
        grabMode = on;
        if (grabMode)
        {
            sketchMode = false;
            dismissTextEntry();
        }
        frozenHots = hotSpots();
        setChoice (fp::analyzerFreezeIndex, grabMode ? 1.0f : 0.0f);
        syncControls();
    }

    void MrFabPiView::setSketchPreviewDesignPoints (std::vector<juce::Point<float>> pts)
    {
        sketchPts = std::move (pts);
        repaint();
    }

    void MrFabPiView::cancelSketch()
    {
        sketchPts.clear();
        sketchMode = false;
        drag = Drag::none;
        syncControls();
    }

    void MrFabPiView::projectChanged() { refresh(); }

    void MrFabPiView::libraryChanged()
    {
        presetsLoaded = false;
        if (const auto* e = effect())
        {
            reloadPresets();
            updatePresetLabel (captureParams (*e));
            syncControls();
        }
    }

    // -----------------------------------------------------------------------------------------
    // Owner-contained overlays
    void MrFabPiView::showOverlay (const juce::String& title, std::unique_ptr<juce::Component> content, float maxW, float maxH)
    {
        dismissTextEntry();
        closeOverlays();
        overlay = std::make_unique<OverlayFrame> (*this, title, std::move (content), maxW, maxH);
        addAndMakeVisible (*overlay);
        layoutOverlay();
        overlay->toFront (true);
        overlay->grabKeyboardFocus();
        repaint();
    }

    void MrFabPiView::closeOverlays()
    {
        if (overlay != nullptr)
        {
            removeChildComponent (overlay.get());
            overlay.reset();
            repaint();
        }
    }

    bool MrFabPiView::isAnyOverlayOpen() const noexcept { return overlay != nullptr; }

    void MrFabPiView::layoutOverlay()
    {
        if (overlay != nullptr)
        {
            overlay->setBounds (getLocalBounds());
            overlay->resized();
        }
    }

    void MrFabPiView::openHelpOverlay()
    {
        const auto* guide = guides::find ("mr-fab-pi");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr. Fab-pi: the help guide is not available in this build.");
            return;
        }
        showOverlay ("Mr. Fab-pi " + dotChar() + " Walkthroughs & Help", std::make_unique<HelpContent> (*guide), 640.0f, 520.0f);
    }

    void MrFabPiView::openRackOverlay()
    {
        showOverlay ("Mr. Fab-pi " + dotChar() + " All controls (" + juce::String (fp::paramCount) + ")",
                     std::make_unique<Rack> (*this), 560.0f, 520.0f);
    }

    void MrFabPiView::openLookOverlay()
    {
        showOverlay ("Look " + dotChar() + " " + juce::String (static_cast<int> (ui::looks().size())) + " available",
                     std::make_unique<LookPickerContent> (*this), 480.0f, 440.0f);
    }

    void MrFabPiView::openDynamicsOverlay()
    {
        if (selBand < 0 || ! bandExists (selBand))
            return;
        showOverlay ("Band " + juce::String (selBand + 1) + " " + dotChar() + " Dynamics & Spectral",
                     std::make_unique<BandDetailContent> (*this, selBand, true), 520.0f, 420.0f);
    }

    void MrFabPiView::openBandSettingsOverlay (int band)
    {
        if (band < 0 || ! bandExists (band))
            return;
        showOverlay ("Band " + juce::String (band + 1) + " " + dotChar() + " All 18 Settings",
                     std::make_unique<BandDetailContent> (*this, band, false), 540.0f, 480.0f);
    }

    void MrFabPiView::openSavePresetOverlay()
    {
        if (effect() == nullptr)
            return;
        showOverlay ("Save user preset", std::make_unique<SavePresetContent> (*this), 440.0f, 200.0f);
    }

    void MrFabPiView::openDeletePresetOverlay()
    {
        if (! canDeleteActivePreset())
            return;
        const auto name = presetEntries[static_cast<size_t> (activePresetIndex)].name;
        showOverlay ("Delete user preset", std::make_unique<DeletePresetContent> (*this, name), 440.0f, 170.0f);
    }

    std::unique_ptr<juce::Component> MrFabPiView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-fab-pi");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    // -----------------------------------------------------------------------------------------
    // MIDI Learn
    void MrFabPiView::midiArm (int paramIndex)
    {
        armedParam = paramIndex;
        const auto* sp = specAt (paramIndex);
        studio.setMessage (juce::String ("Mr. Fab-pi MIDI Learn: move a controller to map ")
                           + (sp != nullptr ? juce::String::fromUTF8 (sp->name) : juce::String ("the control")) + ".");
        repaint();
    }

    void MrFabPiView::midiStore()
    {
        juce::String text;
        for (const auto& [cc, idx] : midiMap)
            if (const auto* sp = specAt (idx))
                text << juce::String (cc) << "=" << juce::String (sp->id) << ";";
        for (const auto& [cc, off] : activeMidi)
            text << juce::String (cc) << "=#" << juce::String (off) << ";";
        midiText = text.toStdString();
        storeState();
    }

    void MrFabPiView::storeState()
    {
        const std::string blob = fp::encodeState (hasSavedRef ? savedRef.data() : nullptr, midiText);
        edit ([blob] (model::Effect& e) { e.pluginState = model::SharedBlob (blob); }, false);
    }

    bool MrFabPiView::handleMidiControlChange (int controller, int value)
    {
        value = juce::jlimit (0, 127, value);
        if (armedParam >= 0)
        {
            if (armedParam >= fp::globalParamCount && armActive)
            {
                const int off = (armedParam - fp::globalParamCount) % fp::paramsPerBand;
                midiMap.erase (controller);
                activeMidi[controller] = off;
            }
            else
            {
                activeMidi.erase (controller);
                midiMap[controller] = armedParam;
            }
            armedParam = -1;
            midiStore();
            studio.setMessage ("Mr. Fab-pi MIDI Learn: controller " + juce::String (controller) + " mapped.");
            repaint();
            return true;
        }
        int target = -1;
        if (const auto it = midiMap.find (controller); it != midiMap.end())
            target = it->second;
        else if (const auto at = activeMidi.find (controller); at != activeMidi.end() && selBand >= 0)
            target = fp::bandParam (selBand, at->second);
        const auto* sp = specAt (target);
        if (sp == nullptr)
            return false;
        const double n = static_cast<double> (value) / 127.0;
        double v = 0.0;
        if (sp->toggle || dsp::choiceCount (*sp) > 0)
            v = std::round (sp->min + n * (sp->max - sp->min));
        else if (sp->logarithmic && sp->min > 0.0f)
            v = sp->min * std::pow (static_cast<double> (sp->max) / sp->min, n);
        else
            v = sp->min + n * (sp->max - sp->min);
        setParam (target, static_cast<float> (v), false);
        return true;
    }

    // -----------------------------------------------------------------------------------------
    // Presets
    void MrFabPiView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = fp::specs();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrFabPi))
        {
            PresetEntry pe;
            pe.name = juce::String::fromUTF8 (p.name.c_str());
            pe.group = juce::String::fromUTF8 (p.group.c_str());
            pe.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrFabPi, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                pe.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (pe));
        }
        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrFabPi))
        {
            if (u.type != dsp::EffectType::mrFabPi)
                continue;
            PresetEntry pe;
            pe.name = u.name;
            pe.group = "Your presets";
            pe.readOnly = false;
            const auto vals = effectPresets::valuesFor (u);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                pe.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (pe));
        }
        presetsLoaded = true;
    }

    void MrFabPiView::applyPresetByIndex (int idx)
    {
        if (! presetsLoaded)
            reloadPresets();
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;
        const auto chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetName = chosen.name;
        lastLoadedPresetParams = chosen.params;
        edit ([params = chosen.params] (model::Effect& fx)
        {
            int i = 0;
            for (const auto& sp : fp::specs())
            {
                if (isSoundParam (i))
                {
                    const auto it = params.find (sp.id);
                    fx.params[sp.id] = it != params.end() ? it->second : sp.defaultValue;
                }
                ++i;
            }
            fx.params["soloBand"] = -1.0f;
        }, true);
        manualInspectPlace = -2;
        selBand = firstBandOn();
        syncControls();
        studio.setMessage ("Mr. Fab-pi preset: " + chosen.name);
    }

    void MrFabPiView::restoreActivePreset()
    {
        if (! presetsLoaded)
            reloadPresets();
        if (effect() == nullptr)
            return;
        if (! lastLoadedPresetParams.empty())
        {
            edit ([params = lastLoadedPresetParams] (model::Effect& fx)
            {
                int i = 0;
                for (const auto& sp : fp::specs())
                {
                    if (isSoundParam (i))
                    {
                        const auto it = params.find (sp.id);
                        fx.params[sp.id] = it != params.end() ? it->second : sp.defaultValue;
                    }
                    ++i;
                }
                fx.params["soloBand"] = -1.0f;
            }, true);
            selBand = firstBandOn();
            syncControls();
            studio.setMessage ("Mr. Fab-pi: restored preset " + lastLoadedPresetName + ".");
            return;
        }
        for (size_t i = 0; i < presetEntries.size(); ++i)
            if (presetEntries[i].name == lastLoadedPresetName)
            {
                applyPresetByIndex (static_cast<int> (i));
                return;
            }
        applyInit();
    }

    void MrFabPiView::applyInit()
    {
        if (effect() == nullptr)
            return;
        activePresetIndex = 0;
        lastLoadedPresetName = "Init - Default";
        lastLoadedPresetParams.clear();
        for (const auto& sp : fp::specs())
            lastLoadedPresetParams[sp.id] = sp.defaultValue;
        edit ([] (model::Effect& fx)
        {
            int i = 0;
            for (const auto& sp : fp::specs())
            {
                if (isSoundParam (i))
                    fx.params[sp.id] = sp.defaultValue;
                ++i;
            }
            fx.params["soloBand"] = -1.0f;
        }, true);
        manualInspectPlace = -2;
        selBand = -1;
        syncControls();
        studio.setMessage ("Mr. Fab-pi: initialized to Init - Default.");
    }

    void MrFabPiView::stepPreset (int delta)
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
        const int next = anchorIdx >= 0 ? ((anchorIdx + delta) % count + count) % count : (delta > 0 ? 0 : count - 1);
        applyPresetByIndex (next);
    }

    void MrFabPiView::showPresetMenu()
    {
        reloadPresets();
        juce::PopupMenu menu;
        juce::StringArray groups;
        for (const auto& p : presetEntries)
            if (p.readOnly && ! groups.contains (p.group))
                groups.add (p.group);
        for (const auto& grp : groups)
        {
            juce::PopupMenu sub;
            for (size_t i = 0; i < presetEntries.size(); ++i)
                if (presetEntries[i].readOnly && presetEntries[i].group == grp)
                    sub.addItem (1000 + static_cast<int> (i), presetEntries[i].name, true, static_cast<int> (i) == activePresetIndex);
            menu.addSubMenu (grp, sub);
        }
        bool anyUser = false;
        juce::PopupMenu user;
        for (size_t i = 0; i < presetEntries.size(); ++i)
            if (! presetEntries[i].readOnly)
            {
                user.addItem (1000 + static_cast<int> (i), presetEntries[i].name, true, static_cast<int> (i) == activePresetIndex);
                anyUser = true;
            }
        if (anyUser)
            menu.addSubMenu ("Your presets", user);
        menu.addSeparator();
        menu.addItem (1, "Save current settings as preset...");
        menu.addItem (2, "Restore current preset");
        menu.addItem (3, "Initialize to Init - Default");
        menu.addItem (4, "Open preset browser...");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetBtn.get()),
                            [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0) return;
                                if (result == 1) safe->openSavePresetOverlay();
                                else if (result == 2) safe->restoreActivePreset();
                                else if (result == 3) safe->applyInit();
                                else if (result == 4) EffectPresetView::open (safe->studio, safe->effectId, *safe->presetBtn);
                                else if (result >= 1000) safe->applyPresetByIndex (result - 1000);
                            });
    }

    void MrFabPiView::saveUserPreset (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const juce::String name = rawName.trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf ("/\\:*?\"<>|") || name.contains (".."))
        {
            studio.setMessage ("Mr. Fab-pi: use a preset name of 1 to 64 characters without / \\ : * ? \" < > | or ..");
            return;
        }

        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrFabPi;
        p.name = name;
        for (const auto& sp : fp::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = it != live.end() ? it->second : sp.defaultValue;
        }
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrFabPi);
        const auto saved = effectPresets::save (folder, p);
        if (saved.failed())
        {
            studio.setMessage (saved.getErrorMessage());
            return;
        }
        lastLoadedPresetName = name;
        lastLoadedPresetParams = live;
        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr. Fab-pi: saved user preset " + name + ".");
    }

    bool MrFabPiView::canDeleteActivePreset() const noexcept
    {
        return activePresetIndex >= 0
               && static_cast<size_t> (activePresetIndex) < presetEntries.size()
               && ! presetEntries[static_cast<size_t> (activePresetIndex)].readOnly;
    }

    bool MrFabPiView::deleteActiveUserPreset()
    {
        if (! canDeleteActivePreset())
            return false;
        const auto name = presetEntries[static_cast<size_t> (activePresetIndex)].name;
        const auto userList = effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrFabPi);
        bool removed = false;
        for (const auto& u : userList)
        {
            if (u.type == dsp::EffectType::mrFabPi && u.name == name && u.file.existsAsFile())
                removed = u.file.deleteFile() || removed;
        }
        if (! removed)
        {
            const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrFabPi);
            const auto target = effectPresets::fileFor (folder, name);
            if (target.existsAsFile())
                removed = target.deleteFile();
        }
        if (removed)
        {
            reloadPresets();
            studio.saveBrowserLibrary();
            activePresetIndex = -1;
            lastLoadedPresetName = "Init - Default";
            lastLoadedPresetParams.clear();
            refresh();
            studio.setMessage ("Mr. Fab-pi: deleted user preset " + name + ".");
        }
        return removed;
    }

    void MrFabPiView::updatePresetLabel (const std::map<std::string, float>& live)
    {
        int matched = -1;
        for (size_t i = 0; i < presetEntries.size(); ++i)
            if (soundEqual (live, presetEntries[i].params))
            {
                matched = static_cast<int> (i);
                break;
            }

        if (matched >= 0)
        {
            activePresetIndex = matched;
            lastLoadedPresetName = presetEntries[static_cast<size_t> (matched)].name;
            lastLoadedPresetParams = presetEntries[static_cast<size_t> (matched)].params;
            presetLabel = lastLoadedPresetName;
        }
        else
        {
            activePresetIndex = -1;
            presetLabel = lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " *") : juce::String ("Custom *");
        }
        if (presetBtn != nullptr)
            presetBtn->setLabel (presetLabel);
    }

    // -----------------------------------------------------------------------------------------
    // A / B compare
    void MrFabPiView::captureActiveSlot()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const auto live = captureParams (*e);
        auto& dst = abSlots[static_cast<size_t> (activeAbSlot)];
        dst.clear();
        int i = 0;
        for (const auto& sp : fp::specs())
        {
            if (isSoundParam (i))
                dst[sp.id] = live.at (sp.id);
            ++i;
        }
        if (! abInitialized)
        {
            abSlots[1 - static_cast<size_t> (activeAbSlot)] = dst;
            abInitialized = true;
        }
    }

    void MrFabPiView::switchAbSlot (int slot)
    {
        slot = juce::jlimit (0, 1, slot);
        if (effect() == nullptr || slot == activeAbSlot)
            return;
        captureActiveSlot();
        activeAbSlot = slot;
        const auto snapshot = abSlots[static_cast<size_t> (slot)];
        edit ([snapshot] (model::Effect& e)
        {
            for (const auto& [k, v] : snapshot)
                e.params[k] = v;
        }, true);
        if (selBand >= 0 && ! bandExists (selBand))
            selBand = firstBandOn();
        syncControls();
        studio.setMessage (slot == 0 ? "Mr. Fab-pi: compare bank A." : "Mr. Fab-pi: compare bank B.");
    }

    void MrFabPiView::copyAbSlot()
    {
        if (effect() == nullptr)
            return;
        captureActiveSlot();
        const size_t src = static_cast<size_t> (activeAbSlot);
        abSlots[1 - src] = abSlots[src];
        studio.setMessage (activeAbSlot == 0 ? "Mr. Fab-pi: copied A to B." : "Mr. Fab-pi: copied B to A.");
        syncControls();
    }

    void MrFabPiView::togglePower()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const bool nowBypassed = e->bypassed || param (fp::activeIndex) < 0.5f;
        beginGesture (fp::activeIndex, true);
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
                fx.params["soloBand"] = -1.0f;
            }
        }, false);
        beginGesture (fp::activeIndex, false);
    }

    // -----------------------------------------------------------------------------------------
    void MrFabPiView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }

        const auto live = captureParams (*e);
        int i = 0;
        for (const auto& sp : fp::specs())
        {
            values[static_cast<size_t> (i)] = live.at (sp.id);
            ++i;
        }
        bypassed = e->bypassed || values[static_cast<size_t> (fp::activeIndex)] < 0.5f;

        const std::string blob = e->pluginState.str();
        if (blob != lastBlob)
        {
            lastBlob = blob;
            bool has = false;
            std::string midi;
            std::array<float, kPts> ref {};
            if (fp::decodeState (blob, ref.data(), has, midi))
            {
                hasSavedRef = has;
                if (has) savedRef = ref;
                midiText = midi;
            }
            else
            {
                hasSavedRef = false;
                midiText.clear();
            }
            midiMap.clear();
            activeMidi.clear();
            juce::StringArray toks;
            toks.addTokens (juce::String (midiText), ";", "");
            for (const auto& tok : toks)
            {
                const int cc = tok.upToFirstOccurrenceOf ("=", false, false).getIntValue();
                const auto rhs = tok.fromFirstOccurrenceOf ("=", false, false);
                if (rhs.startsWithChar ('#'))
                    activeMidi[cc] = rhs.substring (1).getIntValue();
                else if (const int idx = dsp::paramIndex (dsp::EffectType::mrFabPi, rhs.toStdString()); idx >= 0)
                    midiMap[cc] = idx;
            }
        }

        if (selBand >= 0 && ! bandExists (selBand))
            selBand = firstBandOn();
        else if (selBand < 0)
            selBand = firstBandOn();

        curveDirty = true;
        captureActiveSlot();
        if (! presetsLoaded)
            reloadPresets();
        updatePresetLabel (live);
        syncModel();
        syncControls();
    }

    int MrFabPiView::inspectPlacementFilter() const noexcept
    {
        int firstPlace = -1;
        bool mixed = false;
        for (int b = 0; b < fp::bandCount; ++b)
        {
            if (! bandOn (b))
                continue;
            const int pl = juce::jlimit (0, fp::placeCount - 1, juce::roundToInt (bandValue (b, fp::bPlace)));
            if (firstPlace < 0)
                firstPlace = pl;
            else if (pl != firstPlace)
                mixed = true;
        }
        if (! mixed)
            return -1;
        if (manualInspectPlace >= 0)
        {
            for (int b = 0; b < fp::bandCount; ++b)
                if (bandOn (b) && juce::roundToInt (bandValue (b, fp::bPlace)) == manualInspectPlace)
                    return manualInspectPlace;
        }
        if (selBand >= 0 && bandOn (selBand))
            return juce::jlimit (0, fp::placeCount - 1, juce::roundToInt (bandValue (selBand, fp::bPlace)));
        return firstPlace;
    }

    void MrFabPiView::cycleInspectPlacement()
    {
        std::vector<int> present;
        for (int b = 0; b < fp::bandCount; ++b)
        {
            if (! bandOn (b))
                continue;
            const int pl = juce::jlimit (0, fp::placeCount - 1, juce::roundToInt (bandValue (b, fp::bPlace)));
            if (std::find (present.begin(), present.end(), pl) == present.end())
                present.push_back (pl);
        }
        if (present.size() <= 1u)
        {
            manualInspectPlace = -2;
            return;
        }
        const int cur = inspectPlacementFilter();
        const auto it = std::find (present.begin(), present.end(), cur);
        const size_t nextIdx = (it == present.end()) ? 0u : (static_cast<size_t> (std::distance (present.begin(), it)) + 1u) % present.size();
        manualInspectPlace = present[nextIdx];
        curveDirty = true;
        syncModel();
        repaint();
    }

    juce::String MrFabPiView::sumLegendLabel() const
    {
        const int pf = inspectPlacementFilter();
        if (pf < 0)
            return "Sum";
        return "Sum " + dotChar() + " " + juce::String (kPlaceNames[static_cast<size_t> (juce::jlimit (0, 11, pf))]);
    }

    void MrFabPiView::syncModel()
    {
        if (! curveDirty || model == nullptr)
            return;
        curveDirty = false;
        for (size_t i = 0; i < values.size(); ++i)
            model->setParam (static_cast<int> (i), values[i]);

        const double sr = hostSampleRate();
        const int count = static_cast<int> (curveFreqs.size());
        const int pf = inspectPlacementFilter();

        // Compute combined response without falsely adding unrelated L/R or M/S channels.
        if (pf < 0)
        {
            fp::computeCurveDb (*model, curveFreqs.data(), count, sr, curveDb.data(), -1);
        }
        else
        {
            std::vector<double> tmp (static_cast<size_t> (count), 0.0);
            std::fill (curveDb.begin(), curveDb.end(), 0.0);
            auto addPlace = [&] (int pl)
            {
                fp::computeCurveDb (*model, curveFreqs.data(), count, sr, tmp.data(), pl);
                for (int i = 0; i < count; ++i)
                    curveDb[static_cast<size_t> (i)] += tmp[static_cast<size_t> (i)];
            };
            // Stereo (0) affects L, R, Mid, Side; All (5) affects all speaker groups.
            if (pf >= 1 && pf <= 4)
            {
                addPlace (0);
                addPlace (5);
                addPlace (pf);
            }
            else if (pf == 0)
            {
                addPlace (0);
                addPlace (5);
            }
            else
            {
                addPlace (5);
                if (pf != 5)
                    addPlace (pf);
            }
        }

        // Per-band responses (and dashed dynamic excursion limits) evaluated via native DSP helper.
        const bool dynActive = ! areDynamicsSuspended();
        for (int b = 0; b < fp::bandCount; ++b)
        {
            const auto bs = static_cast<size_t> (b);
            bandHasDynCurve[bs] = false;
            if (! bandExists (b))
                continue;

            const bool wasBypassed = juce::roundToInt (bandValue (b, fp::bEnabled)) == 2;
            if (wasBypassed)
                model->setParam (fp::bandParam (b, fp::bEnabled), 1.0f);

            for (int i = 0; i < count; ++i)
                bandCurveDb[bs][static_cast<size_t> (i)] = fp::evaluateBandMagnitudeDb (*model, b, curveFreqs[static_cast<size_t> (i)], sr);

            const float dynRng = bandValue (b, fp::bDynRange);
            const auto shape = static_cast<fp::Shape> (juce::jlimit (0, 9, juce::roundToInt (bandValue (b, fp::bShape))));
            const bool gainShape = shape == fp::Shape::bell || shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf
                                   || shape == fp::Shape::tiltShelf || shape == fp::Shape::flatTilt;
            if (! wasBypassed && dynActive && gainShape && std::fabs (dynRng) > 0.05f)
            {
                const int gainIdx = fp::bandParam (b, fp::bGain);
                const float origGain = values[static_cast<size_t> (gainIdx)];
                const float gainScale = std::max (0.05f, param (fp::gainScaleIndex));
                const float shiftedGain = juce::jlimit (-30.0f, 30.0f, origGain + dynRng / gainScale);
                model->setParam (gainIdx, shiftedGain);
                for (int i = 0; i < count; ++i)
                    bandDynCurveDb[bs][static_cast<size_t> (i)] = fp::evaluateBandMagnitudeDb (*model, b, curveFreqs[static_cast<size_t> (i)], sr);
                model->setParam (gainIdx, origGain);
                bandHasDynCurve[bs] = true;
            }

            if (wasBypassed)
                model->setParam (fp::bandParam (b, fp::bEnabled), 2.0f);
        }

        if (previewActive)
        {
            for (int k = 0; k < kPts; ++k)
            {
                const double f = fp::pointFrequency (k);
                const double lf = std::log2 (f / 1000.0);
                double pre = -44.0 - 0.55 * lf * lf + 5.2 * std::sin (static_cast<double> (k) * 0.63)
                             + 3.1 * std::cos (static_cast<double> (k) * 1.47);
                for (const double pk : { 58.0, 225.0, 620.0, 1850.0, 4400.0 })
                    pre += 8.5 * std::exp (-std::pow (std::log2 (f / pk) / 0.10, 2.0));
                if (f > 11000.0)
                    pre -= 3.5 * std::log2 (f / 11000.0);
                preDb[static_cast<size_t> (k)] = static_cast<float> (pre);
                scDb[static_cast<size_t> (k)] = static_cast<float> (pre - 12.0 + 7.5 * std::exp (-std::pow (std::log2 (f / 68.0) / 0.45, 2.0)));
                const double pos = std::log (f / 20.0) / std::log (1000.0) * static_cast<double> (curveFreqs.size() - 1);
                const auto i0 = static_cast<size_t> (std::clamp (static_cast<int> (pos), 0, static_cast<int> (curveFreqs.size()) - 2));
                const double eq = curveDb[i0] + (curveDb[i0 + 1] - curveDb[i0]) * (pos - static_cast<double> (i0));
                postDb[static_cast<size_t> (k)] = static_cast<float> (pre + eq);
            }
            meterL = 0.78f;
            meterR = 0.80f;
            holdL = 0.81f;
            holdR = 0.82f;
            peakHoldDbL = -12.4f;
            peakHoldDbR = -12.2f;
            lastTel.peakL = 0.245f;
            lastTel.peakR = 0.246f;
        }

        geometryDirty = true;
    }

    void MrFabPiView::rebuildStaticGridCache()
    {
        const auto grid = gridRect();
        const double R = rangeDb();
        if (cachedGridRect == grid && std::abs (cachedRangeDb - R) < 1.0e-6 && ! cachedGridMajor.isEmpty())
            return;

        cachedGridRect = grid;
        cachedRangeDb = R;
        cachedGridMajor.clear();
        cachedGridMinor.clear();
        cachedGridZero.clear();

        const std::array<double, 31> freqs {
            20, 30, 40, 50, 60, 70, 80, 90, 100, 150, 200, 300, 400, 500, 600, 700, 800, 900,
            1000, 1500, 2000, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 15000, 20000 };
        for (const double f : freqs)
        {
            const float x = freqToX (f);
            const bool major = (f == 20.0 || f == 50.0 || f == 100.0 || f == 200.0 || f == 500.0
                                || f == 1000.0 || f == 2000.0 || f == 5000.0 || f == 10000.0 || f == 20000.0);
            auto& target = major ? cachedGridMajor : cachedGridMinor;
            target.startNewSubPath (x, grid.getY());
            target.lineTo (x, grid.getBottom());
        }

        for (int k = -4; k <= 4; ++k)
        {
            const float y = dbToY (R * static_cast<double> (k) / 4.0);
            auto& target = (k == 0) ? cachedGridZero : cachedGridMajor;
            target.startNewSubPath (grid.getX(), y);
            target.lineTo (grid.getRight(), y);
        }
        geometryDirty = true;
    }

    void MrFabPiView::rebuildCurveGeometryCache()
    {
        rebuildStaticGridCache();
        if (! geometryDirty)
            return;
        geometryDirty = false;

        const auto grid = gridRect();
        const float y0 = dbToY (0.0);
        const float xLeft = grid.getX();
        const float xRight = grid.getRight();

        auto buildCurvePath = [&] (const std::vector<double>& dbVals, juce::Path& strokePath, juce::Path* fillPath)
        {
            strokePath.clear();
            if (fillPath != nullptr)
                fillPath->clear();
            for (size_t i = 0; i < curveFreqs.size(); ++i)
            {
                const float x = freqToX (curveFreqs[i]);
                const float y = juce::jlimit (grid.getY() - 220.0f, grid.getBottom() + 260.0f, dbToY (dbVals[i]));
                if (i == 0)
                {
                    strokePath.startNewSubPath (x, y);
                    if (fillPath != nullptr)
                    {
                        fillPath->startNewSubPath (xLeft, y0);
                        fillPath->lineTo (x, y);
                    }
                }
                else
                {
                    strokePath.lineTo (x, y);
                    if (fillPath != nullptr)
                        fillPath->lineTo (x, y);
                }
            }
            if (fillPath != nullptr)
            {
                fillPath->lineTo (xRight, y0);
                fillPath->closeSubPath();
            }
        };

        buildCurvePath (curveDb, cachedSumPath, nullptr);

        for (int b = 0; b < fp::bandCount; ++b)
        {
            const auto bs = static_cast<size_t> (b);
            cachedBandStroke[bs].clear();
            cachedBandFill[bs].clear();
            cachedBandDynStroke[bs].clear();
            cachedBandDynFill[bs].clear();
            if (! bandExists (b))
                continue;
            buildCurvePath (bandCurveDb[bs], cachedBandStroke[bs], &cachedBandFill[bs]);
            if (bandHasDynCurve[bs])
            {
                juce::Path rawDyn;
                buildCurvePath (bandDynCurveDb[bs], rawDyn, nullptr);
                const float dashDyn[2] { 3.5f, 4.0f };
                juce::PathStrokeType (1.05f).createDashedStroke (cachedBandDynStroke[bs], rawDyn, dashDyn, 2);
                // Band polygon between static curve and dynamic limit curve
                cachedBandDynFill[bs].startNewSubPath (freqToX (curveFreqs.front()),
                                                       juce::jlimit (grid.getY() - 220.0f, grid.getBottom() + 260.0f, dbToY (bandCurveDb[bs].front())));
                for (size_t i = 1; i < curveFreqs.size(); ++i)
                    cachedBandDynFill[bs].lineTo (freqToX (curveFreqs[i]),
                                                  juce::jlimit (grid.getY() - 220.0f, grid.getBottom() + 260.0f, dbToY (bandCurveDb[bs][i])));
                for (size_t i = curveFreqs.size(); i-- > 0;)
                    cachedBandDynFill[bs].lineTo (freqToX (curveFreqs[i]),
                                                  juce::jlimit (grid.getY() - 220.0f, grid.getBottom() + 260.0f, dbToY (bandDynCurveDb[bs][i])));
                cachedBandDynFill[bs].closeSubPath();
            }
        }
    }

    void MrFabPiView::syncControls()
    {
        if (modeBtn == nullptr)
            return;

        const int mode = juce::jlimit (0, 2, juce::roundToInt (param (fp::processingModeIndex)));
        const int res = juce::jlimit (0, 4, juce::roundToInt (param (fp::linearResolutionIndex)));
        modeBtn->setLabel (mode == 2
                               ? (juce::String (kModeShort[2]) + " " + dotChar() + " " + kResNames[static_cast<size_t> (res)])
                               : juce::String (kModeShort[static_cast<size_t> (mode)]));
        const int lat = lastTel.latencySamples > 0 ? lastTel.latencySamples
                                                   : (mode == 1 ? fp::naturalPhaseLatencySamples
                                                                : (mode == 2 ? fp::linearPhaseLatency (res, hostSampleRate()) : 0));
        modeBtn->setTooltip ("Processing mode (" + modeBtn->getButtonText() + ") " + dotChar() + " Latency: "
                             + juce::String (lat) + " samples at " + juce::String (hostSampleRate() / 1000.0, 1) + " kHz");

        const int ch = juce::jlimit (0, 2, juce::roundToInt (param (fp::characterModeIndex)));
        charBtn->setLabel (kCharNames[static_cast<size_t> (ch)]);

        {
            const int pct = juce::roundToInt (param (fp::gainScaleIndex) * 100.0f);
            const float db = param (fp::outputGainDbIndex);
            juce::String o = juce::String (pct) + "% " + dotChar() + " "
                             + (db <= fp::silenceOutputDb ? (minusChar() + infChar()) : formatDb (db)) + " dB";
            if (param (fp::autoGainIndex) >= 0.5f) o << " " << dotChar() << " Auto";
            if (param (fp::phaseInvertIndex) >= 0.5f) o << " " << dotChar() << " " << phaseChar();
            outBtn->setLabel (o);
        }

        preBtn->setOn (param (fp::analyzerPreIndex) >= 0.5f);
        postBtn->setOn (param (fp::analyzerPostIndex) >= 0.5f);
        scBtn->setOn (param (fp::analyzerScIndex) >= 0.5f);
        holdBtn->setOn (param (fp::analyzerFreezeIndex) >= 0.5f);
        rangeBtn->setLabel (plusMinus() + juce::String (static_cast<int> (rangeDb())) + " dB " + dropTri());

        pianoBtn->setOn (param (fp::pianoVisibleIndex) >= 0.5f);
        sketchBtn->setOn (sketchMode);
        grabBtn->setOn (grabMode);
        addBandBtn->dimmed = occupiedBandCount() >= fp::bandCount;
        instBtn->setOn (showInstances);
        matchBtn->setOn (showMatch);
        midiBtn->setOn (midiLearn);
        fullBtn->setOn (fullScreenActive);

        slotABtn->setOn (activeAbSlot == 0);
        slotBBtn->setOn (activeAbSlot == 1);
        copyBtn->setLabel (activeAbSlot == 0 ? "A" + arrowChar() + "B" : "B" + arrowChar() + "A");
        copyBtn->setTooltip (activeAbSlot == 0 ? "Copy bank A to bank B" : "Copy bank B to bank A");
        powerBtn->setOn (! bypassed);
        powerBtn->setTooltip (juce::String (bypassed ? "Bypassed" : "Active") + ". Click-free 10 ms true bypass aligned to latency.");

        undoBtn->dimmed = ! studio.canUndo();
        redoBtn->dimmed = ! studio.canRedo();
        controlsFootBtn->setLabel (map.s < 0.68f ? juce::String ("454") : ("Controls " + dotChar() + " 454"));
        deletePresetBtn->dimmed = ! canDeleteActivePreset();
        deletePresetBtn->setEnabled (canDeleteActivePreset());
        lookBtn->setLabel (currentLook().name);

        const int pct = juce::roundToInt (currentScale() * 100.0f);
        sizeBtn->setLabel (juce::String (pct) + "%");
        presetBtn->setLabel (presetLabel);

        layoutPill();
        repaint();
    }

    void MrFabPiView::timerCallback()
    {
        if (entryErrorTicks > 0)
        {
            if (--entryErrorTicks == 0)
            {
                entryErrorText.clear();
                repaint();
            }
        }

        bool changed = false;
        if (const int ch = channel(); ch >= 0)
        {
            auto poll = [&] (int i)
            {
                const auto* sp = specAt (i);
                if (sp == nullptr)
                    return;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, sp->id))
                {
                    const float sv = sanitize (i, *v);
                    if (std::fabs (sv - values[static_cast<size_t> (i)]) > 1.0e-4f)
                    {
                        values[static_cast<size_t> (i)] = sv;
                        changed = true;
                    }
                }
            };
            for (int i = 0; i < fp::globalParamCount; ++i)
                poll (i);
            for (int b = 0; b < fp::bandCount; ++b)
                for (int off : { fp::bEnabled, fp::bFreq, fp::bGain, fp::bQ, fp::bDynRange })
                    poll (fp::bandParam (b, off));
        }
        if (changed)
        {
            bypassed = (effect() != nullptr && effect()->bypassed) || values[static_cast<size_t> (fp::activeIndex)] < 0.5f;
            curveDirty = true;
            syncControls();
        }
        syncModel();

        if (! previewActive)
        {
            fp::Telemetry tel;
            bool have = false;
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                tel = fp::readTelemetry (*fx);
                have = true;
            }
            const bool audible = have && std::max (tel.peakL, tel.peakR) > 1.0e-5f;
            const bool wasLive = liveAudio;
            liveAudio = audible;
            auto toDb = [] (float linear)
            {
                return linear > 1.0e-6f ? 20.0f * std::log10 (linear) : -120.0f;
            };
            auto toLevel = [&] (float linear)
            {
                return juce::jlimit (0.0f, 1.0f, (toDb (linear) + 60.0f) / 60.0f);
            };
            const float a = audible ? 0.55f : 0.25f;
            const float tl = audible ? toLevel (tel.peakL) : 0.0f;
            const float tr = audible ? toLevel (tel.peakR) : 0.0f;
            const float oldL = meterL, oldR = meterR;
            meterL += (tl - meterL) * a;
            meterR += (tr - meterR) * a;
            holdL = std::max (tl, holdL - 0.008f);
            holdR = std::max (tr, holdR - 0.008f);
            const float dbL = audible ? toDb (tel.peakL) : -120.0f;
            const float dbR = audible ? toDb (tel.peakR) : -120.0f;
            peakHoldDbL = dbL >= peakHoldDbL ? dbL : std::max (-120.0f, peakHoldDbL - 0.4f);
            peakHoldDbR = dbR >= peakHoldDbR ? dbR : std::max (-120.0f, peakHoldDbR - 0.4f);

            // Freeze stops spectrum refresh while meters & controls keep updating.
            if (param (fp::analyzerFreezeIndex) < 0.5f)
            {
                for (size_t k = 0; k < static_cast<size_t> (kPts); ++k)
                {
                    preDb[k] += ((have ? tel.preSpectrumDb[k] : -120.0f) - preDb[k]) * 0.6f;
                    postDb[k] += ((have ? tel.postSpectrumDb[k] : -120.0f) - postDb[k]) * 0.6f;
                    scDb[k] += ((have ? tel.scSpectrumDb[k] : -120.0f) - scDb[k]) * 0.6f;
                }
            }
            lastTel = tel;
            if (std::fabs (meterL - oldL) + std::fabs (meterR - oldR) > 0.002f || wasLive != liveAudio || audible)
                changed = true;
            if (changed || audible)
            {
                repaint (map.rect (12.0f, layoutMetrics.graphY, 936.0f, layoutMetrics.graphH).expanded (2));
                repaint (map.rect (650.0f, layoutMetrics.footY, 156.0f, layoutMetrics.footH).expanded (2));
            }
        }
        else if (changed)
        {
            repaint();
        }

        if ((showInstances || showMatch) && side != nullptr)
        {
            if (++sideTick % 8 == 0)
                side->refreshList();
            side->tick();
        }
    }

    void MrFabPiView::lookAndFeelChanged()
    {
        cachedGridMajor.clear();
        geometryDirty = true;
        syncControls();
        repaint();
    }

    // -----------------------------------------------------------------------------------------
    // Menus and window
    void MrFabPiView::showScaleMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1000, "Full Screen", true, fullScreenActive);
        menu.addItem (1001, "Set Current Size as Default");
        menu.addItem (1002, "Reset Default Size");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0) return;
                                if (result == 1000) safe->toggleFullScreen();
                                else if (result == 1001)
                                {
                                    MrFabPiView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr. Fab-pi: saved " + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "% as default scale.");
                                }
                                else if (result == 1002)
                                {
                                    MrFabPiView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr. Fab-pi: reset default scale to 100%.");
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrFabPiView::toggleFullScreen()
    {
        if (auto* top = getTopLevelComponent())
        {
            if (auto* peer = top->getPeer())
            {
                const bool entering = ! peer->isFullScreen();
                if (entering)
                {
                    preFullScreenBounds = top->getBounds();
                    peer->setFullScreen (true);
                    fullScreenActive = true;
                }
                else
                {
                    peer->setFullScreen (false);
                    fullScreenActive = false;
                    if (! preFullScreenBounds.isEmpty())
                        top->setBounds (preFullScreenBounds);
                }
                syncControls();
            }
        }
    }

    void MrFabPiView::showModeMenu()
    {
        juce::PopupMenu m;
        const int mode = juce::roundToInt (param (fp::processingModeIndex));
        const int res = juce::roundToInt (param (fp::linearResolutionIndex));
        const double sr = hostSampleRate();
        m.addItem (1, "Zero Latency (0 samples, analog-matched magnitude)", true, mode == 0);
        m.addItem (2, "Natural Phase (16 samples, analog-matched magnitude & phase)", true, mode == 1);
        m.addItem (3, "Linear Phase (" + juce::String (fp::linearPhaseLatency (res, sr)) + " samples at " + juce::String (sr / 1000.0, 1) + " kHz)", true, mode == 2);
        m.addSeparator();
        for (int r = 0; r < 5; ++r)
            m.addItem (11 + r, juce::String ("Linear resolution: ") + kResNames[static_cast<size_t> (r)]
                                   + " (" + juce::String (fp::linearPhaseLatency (r, sr)) + " samples)"
                                   + (r >= 3 ? " - dynamics suspended" : ""),
                       true, r == res);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (modeBtn.get()),
                         [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int r)
                         {
                             if (safe == nullptr || r == 0) return;
                             if (r <= 3) safe->setChoice (fp::processingModeIndex, static_cast<float> (r - 1));
                             else
                             {
                                 safe->beginGesture (fp::linearResolutionIndex, true);
                                 safe->setParams ({ { fp::linearResolutionIndex, static_cast<float> (r - 11) }, { fp::processingModeIndex, 2.0f } }, false);
                                 safe->beginGesture (fp::linearResolutionIndex, false);
                             }
                         });
    }

    void MrFabPiView::showAnalyzerMenu (juce::Component& anchor)
    {
        juce::PopupMenu m;
        m.addItem (1, "Pre (input)", true, param (fp::analyzerPreIndex) >= 0.5f);
        m.addItem (2, "Post (output)", true, param (fp::analyzerPostIndex) >= 0.5f);
        m.addItem (3, "Side-chain", true, param (fp::analyzerScIndex) >= 0.5f);
        m.addSeparator();
        const int res = juce::roundToInt (param (fp::analyzerResIndex));
        for (int i = 0; i < 4; ++i)
            m.addItem (11 + i, "Resolution " + juce::String (1024 << i), true, i == res);
        m.addSeparator();
        const float tilt = param (fp::analyzerTiltIndex);
        const float tilts[] { 0.0f, 3.0f, 4.5f, 6.0f, 9.0f };
        for (int i = 0; i < 5; ++i)
            m.addItem (21 + i, "Tilt " + juce::String (tilts[i], 1) + " dB/oct", true, std::fabs (tilt - tilts[i]) < 0.05f);
        m.addSeparator();
        m.addItem (30, "Hold (Freeze)", true, param (fp::analyzerFreezeIndex) >= 0.5f);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                         [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int r)
                         {
                             if (safe == nullptr || r == 0) return;
                             const float ts[] { 0.0f, 3.0f, 4.5f, 6.0f, 9.0f };
                             auto flip = [&] (int idx) { safe->setChoice (idx, safe->param (idx) >= 0.5f ? 0.0f : 1.0f); };
                             if (r == 1) flip (fp::analyzerPreIndex);
                             else if (r == 2) flip (fp::analyzerPostIndex);
                             else if (r == 3) flip (fp::analyzerScIndex);
                             else if (r >= 11 && r <= 14) safe->setChoice (fp::analyzerResIndex, static_cast<float> (r - 11));
                             else if (r >= 21 && r <= 25) safe->setChoice (fp::analyzerTiltIndex, ts[r - 21]);
                             else if (r == 30) flip (fp::analyzerFreezeIndex);
                         });
    }

    void MrFabPiView::showCharacterMenu()
    {
        juce::PopupMenu m;
        const int cur = juce::roundToInt (param (fp::characterModeIndex));
        m.addItem (1, "Clean (transparent linear path)", true, cur == 0);
        m.addItem (2, "Subtle (gentle program-dependent colour)", true, cur == 1);
        m.addItem (3, "Warm (tube-like harmonic warmth)", true, cur == 2);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (charBtn.get()),
                         [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int r)
                         {
                             if (safe != nullptr && r > 0) safe->setChoice (fp::characterModeIndex, static_cast<float> (r - 1));
                         });
    }

    void MrFabPiView::showOutputMenu()
    {
        juce::PopupMenu m;
        const float scale = param (fp::gainScaleIndex);
        juce::PopupMenu scaleSub;
        for (const int pct : { 0, 50, 75, 100, 125, 150, 200 })
            scaleSub.addItem (1000 + pct, juce::String (pct) + "%", true, std::abs (scale * 100.0f - static_cast<float> (pct)) < 0.6f);
        m.addSubMenu ("Gain Scale (" + juce::String (juce::roundToInt (scale * 100.0f)) + "%)", scaleSub);

        const float outs[] { -96.0f, -12.0f, -6.0f, -3.0f, 0.0f, 3.0f, 6.0f, 12.0f };
        juce::PopupMenu outSub;
        for (int i = 0; i < 8; ++i)
            outSub.addItem (100 + i, outs[i] <= -95.5f ? ("Output " + minusChar() + infChar()) : ("Output " + formatDb (outs[i]) + " dB"),
                            true, std::fabs (param (fp::outputGainDbIndex) - outs[i]) < 0.05f);
        m.addSubMenu ("Output Gain", outSub);

        m.addSeparator();
        m.addItem (2, "Auto Gain (static makeup)", true, param (fp::autoGainIndex) >= 0.5f);
        m.addItem (3, "Phase Invert (" + phaseChar() + ")", true, param (fp::phaseInvertIndex) >= 0.5f);
        m.addItem (4, "Gain-Q Interaction", true, param (fp::gainQInteractionIndex) >= 0.5f);
        m.addSeparator();
        const int pm = juce::roundToInt (param (fp::outputPanModeIndex));
        m.addItem (11, "Pan mode: L/R", true, pm == 0);
        m.addItem (12, "Pan mode: M/S", true, pm == 1);
        m.addItem (13, "Pan centre", true, std::fabs (param (fp::outputPanIndex)) < 0.005f);
        m.addItem (14, "Pan " + minusChar() + "50%");
        m.addItem (15, "Pan +50%");
        m.addSeparator();
        juce::PopupMenu laySub;
        const int lay = juce::roundToInt (param (fp::channelLayoutIndex));
        const char* layNames[] { "Stereo", "Mono", "5.1", "7.1.4", "9.1.6" };
        for (int i = 0; i < 5; ++i)
            laySub.addItem (200 + i, layNames[i], true, i == lay);
        m.addSubMenu ("Channel Layout", laySub);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (outBtn.get()),
                         [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int r)
                         {
                             if (safe == nullptr || r == 0) return;
                             const float outVals[] { -96.0f, -12.0f, -6.0f, -3.0f, 0.0f, 3.0f, 6.0f, 12.0f };
                             if (r >= 1000) safe->setChoice (fp::gainScaleIndex, static_cast<float> (r - 1000) / 100.0f);
                             else if (r == 2) safe->setChoice (fp::autoGainIndex, safe->param (fp::autoGainIndex) >= 0.5f ? 0.0f : 1.0f);
                             else if (r == 3) safe->setChoice (fp::phaseInvertIndex, safe->param (fp::phaseInvertIndex) >= 0.5f ? 0.0f : 1.0f);
                             else if (r == 4) safe->setChoice (fp::gainQInteractionIndex, safe->param (fp::gainQInteractionIndex) >= 0.5f ? 0.0f : 1.0f);
                             else if (r == 11) safe->setChoice (fp::outputPanModeIndex, 0.0f);
                             else if (r == 12) safe->setChoice (fp::outputPanModeIndex, 1.0f);
                             else if (r == 13) safe->setChoice (fp::outputPanIndex, 0.0f);
                             else if (r == 14) safe->setChoice (fp::outputPanIndex, -0.5f);
                             else if (r == 15) safe->setChoice (fp::outputPanIndex, 0.5f);
                             else if (r >= 100 && r < 108) safe->setChoice (fp::outputGainDbIndex, outVals[r - 100]);
                             else if (r >= 200 && r < 205) safe->setChoice (fp::channelLayoutIndex, static_cast<float> (r - 200));
                         });
    }

    void MrFabPiView::showRangeMenu()
    {
        juce::PopupMenu m;
        const int cur = juce::roundToInt (param (fp::displayRangeIndex));
        for (int i = 0; i < 4; ++i)
            m.addItem (1 + i, plusMinus() + juce::String (static_cast<int> (kRanges[static_cast<size_t> (i)])) + " dB"
                                  + (i < 2 ? "  (mastering)" : "  (mixing)"), true, i == cur);
        m.addSeparator();
        const int res = juce::roundToInt (param (fp::analyzerResIndex));
        juce::PopupMenu resSub;
        for (int i = 0; i < 4; ++i)
            resSub.addItem (21 + i, juce::String (1024 << i) + " pts", true, i == res);
        m.addSubMenu ("Analyzer Resolution", resSub);

        const float tilt = param (fp::analyzerTiltIndex);
        const float tilts[] { 0.0f, 3.0f, 4.5f, 6.0f, 9.0f };
        juce::PopupMenu tiltSub;
        for (int i = 0; i < 5; ++i)
            tiltSub.addItem (31 + i, juce::String (tilts[i], 1) + " dB/oct", true, std::fabs (tilt - tilts[i]) < 0.05f);
        m.addSubMenu ("Analyzer Tilt", tiltSub);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (rangeBtn.get()),
                         [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int r)
                         {
                             if (safe == nullptr || r == 0) return;
                             const float ts[] { 0.0f, 3.0f, 4.5f, 6.0f, 9.0f };
                             if (r >= 1 && r <= 4) safe->setChoice (fp::displayRangeIndex, static_cast<float> (r - 1));
                             else if (r >= 21 && r <= 24) safe->setChoice (fp::analyzerResIndex, static_cast<float> (r - 21));
                             else if (r >= 31 && r <= 35) safe->setChoice (fp::analyzerTiltIndex, ts[r - 31]);
                         });
    }

    void MrFabPiView::showBandMenu (int band)
    {
        if (band < 0 || ! bandExists (band))
            return;
        selectBand (band);
        juce::PopupMenu m, shapes, places;
        const int shape = juce::roundToInt (bandValue (band, fp::bShape));
        const int place = juce::roundToInt (bandValue (band, fp::bPlace));
        for (int i = 0; i < 10; ++i) shapes.addItem (100 + i, kShapeNames[static_cast<size_t> (i)], true, i == shape);
        for (int i = 0; i < 12; ++i) places.addItem (200 + i, kPlaceNames[static_cast<size_t> (i)], true, i == place);
        m.addSubMenu ("Shape", shapes);
        m.addSubMenu ("Placement", places);
        m.addSeparator();
        m.addItem (1, juce::roundToInt (bandValue (band, fp::bEnabled)) == 2 ? "Enable band" : "Bypass band");
        m.addItem (2, "Solo band", true, juce::roundToInt (param (fp::soloBandIndex)) == band);
        m.addItem (3, (place == 3 || place == 4) ? "Split into Mid and Side" : "Split into Left and Right");
        m.addItem (4, "Dynamic: off", std::fabs (bandValue (band, fp::bDynRange)) > 0.05f);
        m.addItem (6, "All 18 settings...");
        m.addItem (5, "Delete band");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                         [safe = juce::Component::SafePointer<MrFabPiView> (this), band] (int r)
                         {
                             if (safe == nullptr || r == 0) return;
                             if (r >= 200) safe->setBandValue (band, fp::bPlace, static_cast<float> (r - 200), true);
                             else if (r >= 100) safe->setBandValue (band, fp::bShape, static_cast<float> (r - 100), true);
                             else if (r == 1)
                             {
                                 const bool byp = juce::roundToInt (safe->bandValue (band, fp::bEnabled)) != 2;
                                 std::vector<std::pair<int, float>> ch { { fp::bandParam (band, fp::bEnabled), byp ? 2.0f : 1.0f } };
                                 if (byp && juce::roundToInt (safe->param (fp::soloBandIndex)) == band)
                                     ch.push_back ({ fp::soloBandIndex, -1.0f });
                                 safe->setParams (ch, true);
                             }
                             else if (r == 2) safe->toggleSolo (band);
                             else if (r == 3) (void) safe->splitBand (band);
                             else if (r == 4) safe->setBandValue (band, fp::bDynRange, 0.0f, true);
                             else if (r == 5) safe->removeBand (band);
                             else if (r == 6) safe->openBandSettingsOverlay (band);
                         });
    }

    void MrFabPiView::showBandJumpMenu()
    {
        juce::PopupMenu m;
        for (int b = 0; b < fp::bandCount; ++b)
        {
            if (! bandExists (b))
                continue;
            const int sh = juce::jlimit (0, 9, juce::roundToInt (bandValue (b, fp::bShape)));
            const int pl = juce::jlimit (0, 11, juce::roundToInt (bandValue (b, fp::bPlace)));
            const juce::String desc = "Band " + juce::String (b + 1) + "  " + dotChar() + "  "
                                      + kShapeNames[static_cast<size_t> (sh)] + "  " + formatHz (bandValue (b, fp::bFreq))
                                      + "  " + formatDb (bandValue (b, fp::bGain)) + " dB  ("
                                      + kPlaceNames[static_cast<size_t> (pl)] + ")";
            m.addItem (1 + b, desc, true, b == selBand);
        }
        if (m.getNumItems() == 0)
            return;
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                         [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int r)
                         {
                             if (safe != nullptr && r >= 1 && r <= fp::bandCount)
                                 safe->selectBand (r - 1);
                         });
    }

    // -----------------------------------------------------------------------------------------
    // Bands, Sketch, Grab, EQ Match
    int MrFabPiView::firstFreeBand() const noexcept
    {
        for (int b = 0; b < fp::bandCount; ++b)
            if (bandValue (b, fp::bEnabled) < 0.5f)
                return b;
        return -1;
    }

    int MrFabPiView::addBandAt (double freqHz, double gainDb, bool checkpoint, int shape)
    {
        const int b = firstFreeBand();
        if (b < 0)
        {
            studio.setMessage ("Mr. Fab-pi: all 24 bands are in use. Delete a band before adding another.");
            return -1;
        }
        std::vector<std::pair<int, float>> ch {
            { fp::bandParam (b, fp::bShape), static_cast<float> (juce::jlimit (0, 9, shape)) },
            { fp::bandParam (b, fp::bFreq), static_cast<float> (juce::jlimit (10.0, 30000.0, snapFreq (freqHz))) },
            { fp::bandParam (b, fp::bGain), static_cast<float> (juce::jlimit (-30.0, 30.0, gainDb)) },
            { fp::bandParam (b, fp::bQ), 1.0f },
            { fp::bandParam (b, fp::bSlope), 12.0f },
            { fp::bandParam (b, fp::bPlace), 0.0f },
            { fp::bandParam (b, fp::bDynRange), 0.0f },
            { fp::bandParam (b, fp::bDynThresh), 1.0f },
            { fp::bandParam (b, fp::bSpectral), 0.0f },
            { fp::bandParam (b, fp::bEnabled), 1.0f } };
        setParams (ch, checkpoint);
        selectBand (b);
        return b;
    }

    void MrFabPiView::removeBand (int band)
    {
        if (band < 0 || band >= fp::bandCount || ! bandExists (band))
            return;
        std::vector<std::pair<int, float>> ch;
        for (int off = 0; off < fp::paramsPerBand; ++off)
            if (const auto* sp = specAt (fp::bandParam (band, off)))
                ch.push_back ({ fp::bandParam (band, off), sp->defaultValue });
        if (juce::roundToInt (param (fp::soloBandIndex)) == band)
            ch.push_back ({ fp::soloBandIndex, -1.0f });
        setParams (ch, true);
        if (selBand == band)
            selBand = firstBandOn();
        layoutPill();
        repaint();
    }

    bool MrFabPiView::splitBand (int band)
    {
        if (band < 0 || band >= fp::bandCount || ! bandExists (band))
            return false;
        const int dst = firstFreeBand();
        if (dst < 0)
        {
            studio.setMessage ("Mr. Fab-pi: all 24 bands are in use; cannot split without a free slot.");
            return false;
        }
        const int origPlace = juce::roundToInt (bandValue (band, fp::bPlace));
        const bool midSide = (origPlace == 3 || origPlace == 4);
        const float placeA = midSide ? 3.0f : 1.0f; // Mid or Left
        const float placeB = midSide ? 4.0f : 2.0f; // Side or Right
        std::vector<std::pair<int, float>> ch;
        for (int off = 0; off < fp::paramsPerBand; ++off)
            ch.push_back ({ fp::bandParam (dst, off), bandValue (band, off) });
        ch.push_back ({ fp::bandParam (band, fp::bPlace), placeA });
        ch.push_back ({ fp::bandParam (dst, fp::bPlace), placeB });
        ch.push_back ({ fp::bandParam (dst, fp::bEnabled), bandValue (band, fp::bEnabled) });
        setParams (ch, true);
        studio.setMessage ("Mr. Fab-pi: band " + juce::String (band + 1) + (midSide ? " is Mid and band " : " is Left and band ")
                           + juce::String (dst + 1) + (midSide ? " is Side." : " is Right."));
        selectBand (band);
        return true;
    }

    void MrFabPiView::toggleSolo (int band)
    {
        if (band < 0 || ! bandExists (band))
            return;
        const bool turningOn = juce::roundToInt (param (fp::soloBandIndex)) != band;
        if (turningOn && juce::roundToInt (bandValue (band, fp::bEnabled)) == 2)
        {
            setParams ({ { fp::bandParam (band, fp::bEnabled), 1.0f }, { fp::soloBandIndex, static_cast<float> (band) } }, true);
            return;
        }
        setChoice (fp::soloBandIndex, turningOn ? static_cast<float> (band) : -1.0f);
    }

    void MrFabPiView::commitSketch()
    {
        if (sketchPts.size() < 4)
        {
            sketchPts.clear();
            repaint();
            return;
        }
        int freeSlots = 0;
        for (int b = 0; b < fp::bandCount; ++b)
            if (bandValue (b, fp::bEnabled) < 0.5f)
                ++freeSlots;
        if (freeSlots <= 0)
        {
            sketchPts.clear();
            studio.setMessage ("Mr. Fab-pi EQ Sketch: all 24 bands are in use.");
            repaint();
            return;
        }

        std::array<float, kPts> in {}, ref {};
        for (int k = 0; k < kPts; ++k)
        {
            const float x = freqToX (fp::pointFrequency (k));
            float v = 0.0f;
            if (x >= sketchPts.front().x && x <= sketchPts.back().x)
            {
                for (size_t i = 1; i < sketchPts.size(); ++i)
                    if (sketchPts[i].x >= x)
                    {
                        const auto& a = sketchPts[i - 1];
                        const auto& b = sketchPts[i];
                        const float t = b.x > a.x ? (x - a.x) / (b.x - a.x) : 0.0f;
                        v = static_cast<float> (yToDb (a.y + (b.y - a.y) * t));
                        break;
                    }
            }
            ref[static_cast<size_t> (k)] = v;
        }
        sketchPts.clear();
        const auto bands = fp::computeEqMatchBandsLog (in.data(), ref.data(), kPts, std::min (6, freeSlots));
        if (bands.empty())
        {
            studio.setMessage ("Mr. Fab-pi EQ Sketch: draw a larger curve (at least 1 dB).");
            repaint();
            return;
        }
        std::vector<std::pair<int, float>> changes;
        size_t next = 0;
        int firstBand = -1;
        for (int b = 0; b < fp::bandCount && next < bands.size(); ++b)
        {
            if (bandValue (b, fp::bEnabled) > 0.5f)
                continue;
            const auto& m = bands[next++];
            if (firstBand < 0) firstBand = b;
            changes.push_back ({ fp::bandParam (b, fp::bShape), static_cast<float> (static_cast<int> (m.shape)) });
            changes.push_back ({ fp::bandParam (b, fp::bFreq), static_cast<float> (m.freqHz) });
            changes.push_back ({ fp::bandParam (b, fp::bGain), static_cast<float> (m.gainDb) });
            changes.push_back ({ fp::bandParam (b, fp::bQ), static_cast<float> (m.q) });
            changes.push_back ({ fp::bandParam (b, fp::bSlope), 12.0f });
            changes.push_back ({ fp::bandParam (b, fp::bPlace), 0.0f });
            changes.push_back ({ fp::bandParam (b, fp::bEnabled), 1.0f });
        }
        setParams (changes, true);
        selectBand (firstBand);
        studio.setMessage ("Mr. Fab-pi EQ Sketch: " + juce::String (static_cast<int> (next)) + " bands created.");
    }

    int MrFabPiView::previewEqMatch (const std::array<float, fp::spectrumPoints>& inputSpec,
                                     const std::array<float, fp::spectrumPoints>& refSpec,
                                     int maxBands)
    {
        pendingMatchBands = fp::computeEqMatchBandsLog (inputSpec.data(), refSpec.data(), kPts,
                                                        juce::jlimit (1, fp::bandCount, maxBands));
        repaint();
        return static_cast<int> (pendingMatchBands.size());
    }

    void MrFabPiView::cancelEqMatchPreview()
    {
        if (! pendingMatchBands.empty())
        {
            pendingMatchBands.clear();
            repaint();
        }
    }

    int MrFabPiView::commitEqMatchPreview()
    {
        if (pendingMatchBands.empty())
            return 0;
        std::vector<std::pair<int, float>> changes;
        size_t next = 0;
        int firstBand = -1;
        for (int b = 0; b < fp::bandCount && next < pendingMatchBands.size(); ++b)
        {
            if (bandValue (b, fp::bEnabled) > 0.5f)
                continue;
            const auto& m = pendingMatchBands[next++];
            if (firstBand < 0) firstBand = b;
            changes.push_back ({ fp::bandParam (b, fp::bShape), static_cast<float> (static_cast<int> (m.shape)) });
            changes.push_back ({ fp::bandParam (b, fp::bFreq), static_cast<float> (m.freqHz) });
            changes.push_back ({ fp::bandParam (b, fp::bGain), static_cast<float> (m.gainDb) });
            changes.push_back ({ fp::bandParam (b, fp::bQ), static_cast<float> (m.q) });
            changes.push_back ({ fp::bandParam (b, fp::bSlope), 12.0f });
            changes.push_back ({ fp::bandParam (b, fp::bPlace), 0.0f });
            changes.push_back ({ fp::bandParam (b, fp::bEnabled), 1.0f });
        }
        pendingMatchBands.clear();
        if (! changes.empty())
        {
            setParams (changes, true);
            if (firstBand >= 0)
                selectBand (firstBand);
            studio.setMessage ("Mr. Fab-pi EQ Match: " + juce::String (static_cast<int> (next)) + " bands committed.");
        }
        return static_cast<int> (next);
    }

    void MrFabPiView::commitGrab (const Hot& hot, double gainDb)
    {
        const int b = addBandAt (hot.hz, gainDb, true, 0);
        if (b >= 0)
            setBandValue (b, fp::bQ, 3.0f, false);
    }

    std::vector<MrFabPiView::Hot> MrFabPiView::hotSpots() const
    {
        const auto& src = param (fp::analyzerPostIndex) >= 0.5f ? postDb : preDb;
        std::vector<float> levels (src.begin(), src.end());
        std::vector<Hot> out;
        for (const auto& s : dsp::spectrum::findHotSpots (levels, 4, 20.0, 20000.0))
            out.push_back ({ s.hz, s.levelDb });
        return out;
    }

    double MrFabPiView::snapFreq (double hz) const noexcept
    {
        if (param (fp::pianoVisibleIndex) < 0.5f || juce::ModifierKeys::currentModifiers.isAltDown())
            return hz;
        return snapFreqRaw (hz);
    }

    bool MrFabPiView::commitNumericEntry (int band, int field, const juce::String& rawText)
    {
        const juce::String s = rawText.trim();
        if (band < 0 || band >= fp::bandCount || ! bandExists (band) || s.isEmpty())
            return false;

        const auto fld = static_cast<PF> (field);
        if (fld == PF::freq)
        {
            if (const auto hz = fp::parseFrequencyText (s.toStdString()))
            {
                setBandValue (band, fp::bFreq, static_cast<float> (juce::jlimit (10.0, 30000.0, *hz)), true);
                return true;
            }
            return false;
        }
        if (fld == PF::slope && s.containsIgnoreCase ("brick"))
        {
            setBandValue (band, fp::bSlope, 97.0f, true);
            return true;
        }
        if (fld == PF::dynThresh && s.containsIgnoreCase ("auto"))
        {
            setBandValue (band, fp::bDynThresh, 1.0f, true);
            return true;
        }

        // Strict numeric validation so malformed strings are visibly rejected.
        juce::String cleaned = s.replace (minusChar(), "-")
                                .replace ("dB/oct", "", true)
                                .replace ("db", "", true)
                                .replace ("hz", "", true)
                                .trim();
        if (cleaned.isEmpty())
            return false;
        char* endPtr = nullptr;
        const double d = std::strtod (cleaned.toRawUTF8(), &endPtr);
        if (endPtr == cleaned.toRawUTF8() || (endPtr != nullptr && *endPtr != '\0') || ! std::isfinite (d))
            return false;

        switch (fld)
        {
            case PF::gain:
                if (d < -30.0 || d > 30.0) return false;
                setBandValue (band, fp::bGain, static_cast<float> (d), true);
                return true;
            case PF::q:
                if (d < 0.025 || d > 40.0) return false;
                setBandValue (band, fp::bQ, static_cast<float> (d), true);
                return true;
            case PF::slope:
                if (d < 0.0 || d > 97.0) return false;
                setBandValue (band, fp::bSlope, static_cast<float> (d), true);
                return true;
            case PF::dynRange:
                if (d < -30.0 || d > 30.0) return false;
                setBandValue (band, fp::bDynRange, static_cast<float> (d), true);
                return true;
            case PF::dynThresh:
                if (d < -60.0 || d > 1.0) return false;
                setBandValue (band, fp::bDynThresh, static_cast<float> (d), true);
                return true;
            default:
                return false;
        }
    }

    void MrFabPiView::dismissTextEntry()
    {
        if (entry != nullptr)
        {
            removeChildComponent (entry.get());
            entry.reset();
            entryBand = -1;
            entryField = -1;
        }
    }

    void MrFabPiView::beginTextEntry (int band, int field, juce::Rectangle<int> where)
    {
        dismissTextEntry();
        if (sketchMode || grabMode)
        {
            sketchMode = false;
            grabMode = false;
            sketchPts.clear();
            syncControls();
        }
        entry = std::make_unique<juce::TextEditor>();
        entry->setMultiLine (false);
        entry->setReturnKeyStartsNewLine (false);
        entry->setFont (monoFont (12.5f));
        entry->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
        entry->setColour (juce::TextEditor::textColourId, colour::text);
        entry->setColour (juce::TextEditor::outlineColourId, colour::accent);
        entry->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
        entry->setColour (juce::TextEditor::highlightColourId, colour::accent);
        entry->setColour (juce::TextEditor::highlightedTextColourId, textOnColour (colour::accent));
        entry->setTitle ("Type a value");
        entryBand = band;
        entryField = field;

        const auto f = static_cast<PF> (field);
        juce::String text;
        if (f == PF::freq) text = juce::String (bandValue (band, fp::bFreq), 2);
        else if (f == PF::gain) text = juce::String (bandValue (band, fp::bGain), 2);
        else if (f == PF::q) text = juce::String (bandValue (band, fp::bQ), 3);
        else if (f == PF::slope) text = juce::String (juce::roundToInt (bandValue (band, fp::bSlope)));
        else if (f == PF::dynRange) text = juce::String (bandValue (band, fp::bDynRange), 2);
        else text = bandValue (band, fp::bDynThresh) > 0.5f ? juce::String ("auto") : juce::String (bandValue (band, fp::bDynThresh), 1);

        entry->setText (text, false);
        entry->setTooltip (f == PF::freq ? "Type frequency: 440, 2.5k, A4, C#3+13" : "Type a number and press Return");
        entry->onReturnKey = [this]
        {
            const juce::String s = entry != nullptr ? entry->getText().trim() : juce::String();
            const int b = entryBand;
            const int fld = entryField;
            if (! commitNumericEntry (b, fld, s))
            {
                entryErrorText = "Invalid value: \"" + s + "\"";
                entryErrorTicks = 90;
                studio.setMessage ("Mr. Fab-pi: invalid entry \"" + s + "\".");
                repaint();
            }
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MrFabPiView> (this)] { if (safe != nullptr) safe->dismissTextEntry(); });
        };
        entry->onEscapeKey = [this]
        {
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MrFabPiView> (this)] { if (safe != nullptr) safe->dismissTextEntry(); });
        };
        entry->onFocusLost = entry->onEscapeKey;
        addAndMakeVisible (*entry);
        entry->setBounds (where.withHeight (std::max (22, where.getHeight())));
        entry->grabKeyboardFocus();
        entry->selectAll();
    }

    // -----------------------------------------------------------------------------------------
    // Geometry (single design-unit coordinate map for painting, pointer hit-tests, and tests)
    void MrFabPiView::computeLayoutMetrics (float logicalH) noexcept
    {
        LayoutMetrics m;
        if (logicalH <= 540.0f)
        {
            // Original 960 x 508 host size: plot panel 234, inspector 103, reclaimed gaps = 508 exact.
            m.designH = 508.0f;
            m.legacyHeight = true;
            m.headerH = 56.0f;
            m.graphY = 64.0f;   m.graphH = 234.0f;
            m.toolbarY = 70.0f; m.toolbarH = 24.0f;
            m.plotY = 99.0f;    m.plotH = 191.0f;
            m.gridY = 100.0f;   m.gridH = 170.0f;
            m.meterY = 99.0f;   m.meterH = 191.0f;
            m.inspY = 304.0f;   m.inspH = 103.0f;
            m.stripY = 415.0f;  m.stripH = 34.0f;
            m.footY = 459.0f;   m.footH = 39.0f;
        }
        else
        {
            // Expanded 960 x 646 design target (exact coordinates from v5.1 specification).
            m.designH = 646.0f;
            m.legacyHeight = false;
            m.headerH = 56.0f;
            m.graphY = 68.0f;   m.graphH = 340.0f;
            m.toolbarY = 78.0f; m.toolbarH = 27.0f;
            m.plotY = 114.0f;   m.plotH = 284.0f;
            m.gridY = 115.0f;   m.gridH = 261.0f;
            m.meterY = 114.0f;  m.meterH = 284.0f;
            m.inspY = 418.0f;   m.inspH = 129.0f;
            m.stripY = 559.0f;  m.stripH = 34.0f;
            m.footY = 605.0f;   m.footH = 39.0f;
        }
        layoutMetrics = m;
    }

    juce::Rectangle<float> MrFabPiView::plotRect() const noexcept
    {
        return { 22.0f, layoutMetrics.plotY, 848.0f, layoutMetrics.plotH };
    }

    juce::Rectangle<float> MrFabPiView::gridRect() const noexcept
    {
        return { 53.0f, layoutMetrics.gridY, 803.0f, layoutMetrics.gridH };
    }

    juce::Rectangle<float> MrFabPiView::meterRect() const noexcept
    {
        return { 880.0f, layoutMetrics.meterY, 58.0f, layoutMetrics.meterH };
    }

    juce::Rectangle<float> MrFabPiView::inspectorRect() const noexcept
    {
        return { 12.0f, layoutMetrics.inspY, 936.0f, layoutMetrics.inspH };
    }

    juce::Rectangle<float> MrFabPiView::pianoRect() const noexcept
    {
        const auto g = gridRect();
        const float ph = layoutMetrics.legacyHeight ? 20.0f : 24.0f;
        return { g.getX(), g.getBottom() - ph, g.getWidth(), ph };
    }

    float MrFabPiView::freqToX (double hz) const noexcept
    {
        const auto g = gridRect();
        const double n = std::log10 (std::max (1.0, hz) / 20.0) / 3.0;
        return g.getX() + g.getWidth() * static_cast<float> (juce::jlimit (0.0, 1.0, n));
    }

    double MrFabPiView::xToFreq (float x) const noexcept
    {
        const auto g = gridRect();
        const double n = juce::jlimit (0.0, 1.0, static_cast<double> ((x - g.getX()) / std::max (1.0f, g.getWidth())));
        return 20.0 * std::pow (1000.0, n);
    }

    double MrFabPiView::rangeDb() const noexcept
    {
        return kRanges[static_cast<size_t> (juce::jlimit (0, 3, juce::roundToInt (param (fp::displayRangeIndex))))];
    }

    float MrFabPiView::dbToY (double db) const noexcept
    {
        const auto g = gridRect();
        const double R = rangeDb();
        const double center = static_cast<double> (g.getY()) + static_cast<double> (g.getHeight()) * 0.5;
        return static_cast<float> (center - db * static_cast<double> (g.getHeight()) / (2.0 * R));
    }

    double MrFabPiView::yToDb (float y) const noexcept
    {
        const auto g = gridRect();
        const double R = rangeDb();
        const double center = static_cast<double> (g.getY()) + static_cast<double> (g.getHeight()) * 0.5;
        return (center - static_cast<double> (y)) * (2.0 * R) / std::max (1.0, static_cast<double> (g.getHeight()));
    }

    juce::Point<float> MrFabPiView::toDesign (juce::Point<float> d) const noexcept
    {
        return { (d.x - map.ox) / map.s, (d.y - map.oy) / map.s + map.yTop };
    }

    juce::Point<float> MrFabPiView::nodePosition (int band) const noexcept
    {
        const auto shape = static_cast<fp::Shape> (juce::jlimit (0, 9, juce::roundToInt (bandValue (band, fp::bShape))));
        double g = 0.0;
        const double sc = static_cast<double> (param (fp::gainScaleIndex));
        if (shape == fp::Shape::bell)
            g = static_cast<double> (bandValue (band, fp::bGain)) * sc;
        else if (shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf)
            g = static_cast<double> (bandValue (band, fp::bGain)) * sc * 0.5;
        // Cut, notch, bandPass, tiltShelf, flatTilt, allPass anchor at 0 dB.
        return { freqToX (bandValue (band, fp::bFreq)), dbToY (g) };
    }

    juce::Point<float> MrFabPiView::clampedNodePosition (int band) const noexcept
    {
        const auto g = gridRect();
        const auto p = nodePosition (band);
        const float bottomClamp = (param (fp::pianoVisibleIndex) >= 0.5f) ? (pianoRect().getY() - 10.0f) : (g.getBottom() - 10.0f);
        return { juce::jlimit (g.getX() + 8.0f, g.getRight() - 8.0f, p.x),
                 juce::jlimit (g.getY() + 11.0f, std::max (g.getY() + 12.0f, bottomClamp), p.y) };
    }

    int MrFabPiView::hitBand (juce::Point<float> p) const noexcept
    {
        int best = -1;
        float bestD = 12.5f; // >= 24 px interaction target diameter at nominal scale
        for (int b = 0; b < fp::bandCount; ++b)
        {
            if (! bandExists (b))
                continue;
            const float d = clampedNodePosition (b).getDistanceFrom (p);
            if (d < bestD || (b == selBand && d < bestD + 2.5f))
            {
                best = b;
                bestD = d;
            }
        }
        return best;
    }

    // -----------------------------------------------------------------------------------------
    void MrFabPiView::layoutPill()
    {
        if (pill == nullptr)
            return;
        pill->setVisible (true);
        pill->ui = map.s;
        pill->rebuildRegions (layoutMetrics.inspH);
        const auto r = inspectorRect();
        pill->setBounds (map.rect (r.getX(), r.getY(), r.getWidth(), r.getHeight()));
        pill->repaint();
    }

    void MrFabPiView::layoutAll()
    {
        const float W = static_cast<float> (std::max (1, getWidth()));
        const float H = static_cast<float> (std::max (1, getHeight()));
        const float aspect = W / H;
        computeLayoutMetrics (aspect > 1.68f ? 508.0f : 646.0f);

        const float s = currentScale();
        const bool compact = scaleIsCompact (s);

        map = {};
        map.compact = compact;
        if (! compact)
        {
            map.s = s;
            map.ox = (W - static_cast<float> (baseWidth) * s) * 0.5f;
            map.oy = std::max (0.0f, (H - layoutMetrics.designH * s) * 0.5f);
            map.yTop = 0.0f;
            map.headerH = juce::roundToInt (58.0f * s);
        }
        else
        {
            const float bodyH = std::max (1.0f, H - static_cast<float> (compactHeaderPx));
            const float bodyDesign = layoutMetrics.designH - 58.0f;
            const float cs = std::max (0.28f, std::min (W / static_cast<float> (baseWidth), bodyH / bodyDesign));
            map.s = cs;
            map.ox = (W - static_cast<float> (baseWidth) * cs) * 0.5f;
            map.yTop = 58.0f;
            map.oy = static_cast<float> (compactHeaderPx) + std::max (0.0f, (bodyH - bodyDesign * cs) * 0.5f);
            map.headerH = compactHeaderPx;
        }

        const std::array<Btn*, 33> allBtns {{
            prevBtn.get(), presetBtn.get(), nextBtn.get(), restoreBtn.get(),
            slotABtn.get(), slotBBtn.get(), copyBtn.get(), powerBtn.get(),
            sketchBtn.get(), grabBtn.get(), pianoBtn.get(), addBandBtn.get(),
            preBtn.get(), postBtn.get(), scBtn.get(), holdBtn.get(), rangeBtn.get(),
            modeBtn.get(), charBtn.get(), outBtn.get(), instBtn.get(),
            matchBtn.get(), midiBtn.get(), controlsBtn.get(), fullBtn.get(),
            controlsFootBtn.get(), initBtn.get(), saveBtn.get(), deletePresetBtn.get(),
            helpBtn.get(), lookBtn.get(), undoBtn.get(), redoBtn.get() }};
        for (auto* b : allBtns)
            if (b != nullptr) b->ui = map.s;
        if (sizeBtn != nullptr)
            sizeBtn->ui = map.s;

        // Header
        if (! compact)
        {
            // Exact proportions from SVG header (scale 1.11628 on 860 -> 960 wide)
            prevBtn->setBounds (map.rect (241.0f, 11.0f, 38.0f, 37.0f));
            presetBtn->setBounds (map.rect (279.0f, 11.0f, 240.0f, 37.0f));
            nextBtn->setBounds (map.rect (519.0f, 11.0f, 38.0f, 37.0f));
            restoreBtn->setBounds (map.rect (565.0f, 11.0f, 38.0f, 37.0f));
            slotABtn->setBounds (map.rect (629.0f, 14.0f, 37.0f, 31.0f));
            slotBBtn->setBounds (map.rect (666.0f, 14.0f, 37.0f, 31.0f));
            copyBtn->setBounds (map.rect (714.0f, 11.0f, 73.0f, 37.0f));
            powerBtn->setBounds (map.rect (805.0f, 11.0f, 139.0f, 37.0f));
        }
        else
        {
            const int y = 4, h = 24;
            int x = 28;
            auto put = [&] (Btn& b, int w) { b.ui = 0.80f; b.setBounds (x, y, w, h); x += w + 3; };
            put (*prevBtn, 20);
            const int presetW = std::max (86, getWidth() - x - 238);
            put (*presetBtn, presetW);
            put (*nextBtn, 20);
            put (*restoreBtn, 24);
            put (*slotABtn, 22);
            put (*slotBBtn, 22);
            put (*copyBtn, 44);
            put (*powerBtn, std::max (78, getWidth() - x - 6));
        }

        // Graph toolbar
        const float ty = layoutMetrics.toolbarY, th = layoutMetrics.toolbarH;
        sketchBtn->setBounds (map.rect (23.0f, ty, 91.0f, th));
        grabBtn->setBounds (map.rect (119.0f, ty, 58.0f, th));
        pianoBtn->setBounds (map.rect (182.0f, ty, 60.0f, th));
        addBandBtn->setBounds (map.rect (247.0f, ty, 76.0f, th));
        preBtn->setBounds (map.rect (563.0f, ty, 53.0f, th));
        postBtn->setBounds (map.rect (621.0f, ty, 54.0f, th));
        scBtn->setBounds (map.rect (680.0f, ty, 48.0f, th));
        holdBtn->setBounds (map.rect (733.0f, ty, 58.0f, th));
        rangeBtn->setBounds (map.rect (796.0f, ty, 73.0f, th));

        // Processing strip
        const float sy = layoutMetrics.stripY, sh = layoutMetrics.stripH;
        modeBtn->setBounds (map.rect (13.0f, sy, 127.0f, sh));
        charBtn->setBounds (map.rect (146.0f, sy, 90.0f, sh));
        outBtn->setBounds (map.rect (242.0f, sy, 145.0f, sh));
        instBtn->setBounds (map.rect (393.0f, sy, 101.0f, sh));
        matchBtn->setBounds (map.rect (500.0f, sy, 104.0f, sh));
        midiBtn->setBounds (map.rect (610.0f, sy, 103.0f, sh));
        controlsBtn->setBounds (map.rect (719.0f, sy, 110.0f, sh));
        fullBtn->setBounds (map.rect (835.0f, sy, 112.0f, sh));

        // Footer
        const float fy = layoutMetrics.footY + 9.0f;
        const float fh = 25.0f;
        controlsFootBtn->setBounds (map.rect (12.0f, fy, 118.0f, fh));
        initBtn->setBounds (map.rect (135.0f, fy, 42.0f, fh));
        saveBtn->setBounds (map.rect (182.0f, fy, 62.0f, fh));
        deletePresetBtn->setBounds (map.rect (246.0f, fy, 58.0f, fh));
        helpBtn->setBounds (map.rect (316.0f, fy, 68.0f, fh));
        lookBtn->setBounds (map.rect (394.0f, fy, 172.0f, fh));
        undoBtn->setBounds (map.rect (572.0f, fy, 36.0f, fh));
        redoBtn->setBounds (map.rect (609.0f, fy, 36.0f, fh));
        sizeBtn->setBounds (map.rect (810.0f, fy, 98.0f, fh));

        // Docked inspector
        layoutPill();

        // Side panel (Instance List / EQ Match) inside plot left
        if (side != nullptr)
        {
            side->ui = map.s;
            side->panelH = std::max (180.0f, layoutMetrics.plotH - 4.0f);
            side->setBounds (map.rect (plotRect().getX() + 2.0f, plotRect().getY() + 2.0f, SidePanel::W, side->panelH));
            side->setVisible (showInstances || showMatch);
            side->toFront (false);
        }

        if (resizeHandle != nullptr)
        {
            resizeHandle->setBounds (map.rect (914.0f, layoutMetrics.footY + 6.0f, 34.0f, 30.0f));
            resizeHandle->toFront (false);
        }

        if (overlay != nullptr)
        {
            layoutOverlay();
            overlay->toFront (false);
        }

        geometryDirty = true;
    }

    void MrFabPiView::resized()
    {
        layoutAll();
        syncControls();
    }

    // -----------------------------------------------------------------------------------------
    // Painting
    void MrFabPiView::paintHeader (juce::Graphics& g)
    {
        const bool on = ! bypassed;
        if (! map.compact)
        {
            // Header strip fill + bottom hairline
            g.setColour (colour::raised);
            g.fillRoundedRectangle (2.0f, 2.0f, 956.0f, 55.0f, 12.0f);
            g.fillRect (2.0f, 40.0f, 956.0f, 17.0f);
            g.setColour (cardBorderColour());
            g.drawLine (3.0f, 58.0f, 957.0f, 58.0f, 1.0f);

            // Identity badge + waveform icon
            const juce::Rectangle<float> badge (14.5f, 11.0f, 37.0f, 37.0f);
            g.setColour (colour::raised.interpolatedWith (colour::accent, 0.10f));
            g.fillRoundedRectangle (badge, 8.5f);
            g.setColour (colour::raised.interpolatedWith (colour::accent, 0.34f));
            g.drawRoundedRectangle (badge.reduced (0.5f), 8.5f, 1.0f);
            tabler::draw (g, tabler::Icon::waveform, badge.withSizeKeepingCentre (24.0f, 24.0f), hiStroke (on, badge.isEmpty() ? colour::raised : colour::raised), 1.85f);

            // Title and subtitle
            g.setColour (colour::text);
            drawFit (g, "Mr. Fab-pi", { 61.0f, 10.0f, 174.0f, 23.0f }, juce::Justification::centredLeft, 18.8f, Weight::semibold, map.s, 10.0f, false, -0.02f);
            g.setColour (readableOn (colour::raised));
            drawFit (g, "24-band mastering & spectral EQ", { 61.0f, 33.0f, 174.0f, 15.0f }, juce::Justification::centredLeft, 11.0f, Weight::medium, map.s, 8.0f);

            // Unified preset pill frame + dividers
            const juce::Rectangle<float> pFrame (241.0f, 11.0f, 316.0f, 37.0f);
            g.setColour (colour::control);
            g.fillRoundedRectangle (pFrame, 7.5f);
            g.setColour (controlBorderColour());
            g.drawRoundedRectangle (pFrame.reduced (0.5f), 7.5f, 1.0f);
            g.setColour (cardBorderColour());
            g.drawLine (279.0f, 17.0f, 279.0f, 42.0f, 1.0f);
            g.drawLine (519.0f, 17.0f, 519.0f, 42.0f, 1.0f);

            // Dividers & A/B inset trough
            g.drawLine (614.0f, 15.0f, 614.0f, 44.0f, 1.0f);
            const juce::Rectangle<float> abFrame (626.0f, 11.0f, 80.0f, 37.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (abFrame, 7.5f);
            g.setColour (controlBorderColour());
            g.drawRoundedRectangle (abFrame.reduced (0.5f), 7.5f, 1.0f);
            g.setColour (cardBorderColour());
            g.drawLine (799.0f, 15.0f, 799.0f, 44.0f, 1.0f);
        }
        else
        {
            g.setColour (colour::raised);
            g.fillRect (0, 0, getWidth(), compactHeaderPx);
            g.setColour (cardBorderColour());
            g.drawLine (0.0f, static_cast<float> (compactHeaderPx) - 0.5f, static_cast<float> (getWidth()), static_cast<float> (compactHeaderPx) - 0.5f, 1.0f);
            tabler::draw (g, tabler::Icon::waveform, { 6.0f, 6.0f, 18.0f, 18.0f }, hiStroke (on, colour::raised), 1.8f);
        }
    }

    void MrFabPiView::paintGraphHeader (juce::Graphics& g)
    {
        const bool on = ! bypassed;
        const float ty = layoutMetrics.toolbarY;
        const float cy = ty + layoutMetrics.toolbarH * 0.5f;

        // Vertical divider after + Band
        g.setColour (cardBorderColour());
        g.drawLine (337.0f, ty + 4.0f, 337.0f, ty + layoutMetrics.toolbarH - 4.0f, 1.0f);

        // Sum legend swatch + label (clickable to cycle placement inspection when mixed)
        g.setColour (sumGoldColour (on));
        g.drawLine (351.0f, cy, 373.0f, cy, 2.2f);
        g.setColour (colour::text);
        drawFit (g, sumLegendLabel(), { 379.0f, ty, 78.0f, layoutMetrics.toolbarH }, juce::Justification::centredLeft, 12.0f, Weight::semibold, map.s, 7.5f);

        // Occupied band slot count (clickable to open band jump list)
        const int occ = occupiedBandCount();
        g.setColour (readableOn (colour::raised));
        drawFit (g, juce::String (occ) + " / 24 bands", { 460.0f, ty, 98.0f, layoutMetrics.toolbarH }, juce::Justification::centredLeft, 11.8f, Weight::semibold, map.s, 7.5f);

        // OUT heading above Stereo Output meter
        g.setColour (readableOn (colour::raised));
        drawFit (g, "OUT", { 880.0f, ty, 58.0f, layoutMetrics.toolbarH }, juce::Justification::centred, 11.2f, Weight::semibold, map.s, 7.2f, false, 0.06f);
    }

    void MrFabPiView::paintSpectrum (juce::Graphics& g, juce::Rectangle<float> grid)
    {
        // Do not draw synthetic analyzer activity in native silence.
        const bool anyActivity = previewActive || liveAudio || param (fp::analyzerFreezeIndex) >= 0.5f;
        if (! anyActivity)
            return;

        const float gy2 = grid.getBottom();
        const float gh = grid.getHeight();
        const float tilt = param (fp::analyzerTiltIndex);
        auto specY = [&] (float db, double f)
        {
            const float tilted = db + tilt * static_cast<float> (std::log2 (std::max (20.0, f) / 1000.0));
            return juce::jlimit (grid.getY() + 1.0f, gy2 + 1.0f, gy2 - juce::jlimit (0.0f, 1.0f, (tilted + 94.0f) / 86.0f) * gh);
        };
        auto trace = [&] (const std::array<float, kPts>& a, bool closed)
        {
            juce::Path p;
            for (int k = 0; k < kPts; ++k)
            {
                const double f = fp::pointFrequency (k);
                const float x = freqToX (f);
                const float y = specY (a[static_cast<size_t> (k)], f);
                if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            if (closed)
            {
                p.lineTo (grid.getRight(), gy2 + 1.0f);
                p.lineTo (grid.getX(), gy2 + 1.0f);
                p.closeSubPath();
            }
            return p;
        };

        if (param (fp::analyzerPreIndex) >= 0.5f)
        {
            const auto preCol = analyzerPreColour();
            juce::ColourGradient mist (preCol.withAlpha (0.28f), 0.0f, grid.getY(), preCol.withAlpha (0.05f), 0.0f, gy2, false);
            g.setGradientFill (mist);
            g.fillPath (trace (preDb, true));
            g.setColour (preCol.withAlpha (0.55f));
            g.strokePath (trace (preDb, false), juce::PathStrokeType (1.0f));
        }
        if (param (fp::analyzerPostIndex) >= 0.5f)
        {
            const auto postCol = analyzerPostColour();
            g.setColour (postCol.withAlpha (0.64f));
            g.strokePath (trace (postDb, false), juce::PathStrokeType (1.05f));
        }
        if (param (fp::analyzerScIndex) >= 0.5f && ! isSidechainMissing())
        {
            const auto scCol = analyzerScColour();
            juce::Path dashed;
            const float dashLen[2] { 4.0f, 3.0f };
            juce::PathStrokeType (1.25f).createDashedStroke (dashed, trace (scDb, false), dashLen, 2);
            g.setColour (scCol.withAlpha (0.85f));
            g.fillPath (dashed);
        }
        if (side != nullptr && side->collisionOn)
        {
            for (int k = 0; k < kPts - 1; ++k)
            {
                const float c = side->collision[static_cast<size_t> (k)];
                if (c < 0.12f)
                    continue;
                const float x1 = freqToX (fp::pointFrequency (k)), x2 = freqToX (fp::pointFrequency (k + 1));
                g.setColour (colour::warning.withAlpha (0.10f + 0.25f * c));
                g.fillRect (x1, grid.getY(), std::max (1.0f, x2 - x1), gh);
            }
        }
    }

    void MrFabPiView::paintCurves (juce::Graphics& g, juce::Rectangle<float> grid)
    {
        rebuildCurveGeometryCache();
        const bool on = ! bypassed;
        const float dashByp[2] { 4.0f, 5.0f };

        // Individual translucent band fills (29% normal, 39% selected) + dashed dynamic limits
        for (int b = 0; b < fp::bandCount; ++b)
        {
            if (! bandExists (b))
                continue;
            const auto bs = static_cast<size_t> (b);
            const bool activeBand = bandOn (b) && on;
            const bool sel = (b == selBand);
            const auto col = fabBandColour (b);

            if (activeBand)
            {
                g.setColour (col.withAlpha (sel ? 0.39f : 0.29f));
                g.fillPath (cachedBandFill[bs]);

                if (bandHasDynCurve[bs])
                {
                    g.setColour (col.withAlpha (0.28f));
                    g.fillPath (cachedBandDynFill[bs]);
                    g.setColour (col.withAlpha (0.85f));
                    g.fillPath (cachedBandDynStroke[bs]);
                }

                g.setColour (col.withAlpha (0.88f));
                g.strokePath (cachedBandStroke[bs], juce::PathStrokeType (sel ? 1.55f : 1.15f, juce::PathStrokeType::beveled, juce::PathStrokeType::rounded));
            }
            else
            {
                juce::Path dPath;
                juce::PathStrokeType (1.1f).createDashedStroke (dPath, cachedBandStroke[bs], dashByp, 2);
                g.setColour (plotAxisInk().withAlpha (0.50f));
                g.fillPath (dPath);
            }
        }

        // EQ Match preview curve (dashed accent before commit)
        if (! pendingMatchBands.empty())
        {
            juce::Path mp;
            for (size_t i = 0; i < curveFreqs.size(); ++i)
            {
                double db = 0.0;
                const double f = curveFreqs[i];
                for (const auto& mb : pendingMatchBands)
                {
                    const double oct = std::log2 (f / std::max (10.0, mb.freqHz));
                    db += mb.gainDb * std::exp (-0.5 * std::pow (oct * mb.q * 1.48, 2.0));
                }
                const float x = freqToX (f);
                const float y = juce::jlimit (grid.getY(), grid.getBottom(), dbToY (db));
                if (i == 0) mp.startNewSubPath (x, y); else mp.lineTo (x, y);
            }
            juce::Path dashed;
            const float dm[2] { 5.0f, 4.0f };
            juce::PathStrokeType (1.8f).createDashedStroke (dashed, mp, dm, 2);
            g.setColour (colour::accent.withAlpha (0.90f));
            g.fillPath (dashed);
        }

        // Combined gold total curve
        const auto gold = sumGoldColour (on);
        if (on)
        {
            g.setColour (gold.withAlpha (0.10f));
            g.strokePath (cachedSumPath, juce::PathStrokeType (5.0f, juce::PathStrokeType::beveled, juce::PathStrokeType::rounded));
        }
        g.setColour (gold);
        g.strokePath (cachedSumPath, juce::PathStrokeType (2.0f, juce::PathStrokeType::beveled, juce::PathStrokeType::rounded));
        (void) grid;
    }

    void MrFabPiView::paintNodes (juce::Graphics& g, juce::Rectangle<float> grid)
    {
        // Paint unselected bands first, selected band last so its high-contrast ring stays on top.
        std::vector<int> order;
        order.reserve (fp::bandCount);
        for (int b = 0; b < fp::bandCount; ++b)
            if (bandExists (b) && b != selBand)
                order.push_back (b);
        if (selBand >= 0 && bandExists (selBand))
            order.push_back (selBand);

        for (int b : order)
        {
            const auto pos = clampedNodePosition (b);
            if (pos.x < grid.getX() - 2.0f || pos.x > grid.getRight() + 2.0f)
                continue;
            const bool bypassedBand = juce::roundToInt (bandValue (b, fp::bEnabled)) == 2;
            const bool sel = (b == selBand);
            const bool hot = (b == hoverBand);
            const auto col = bypassedBand ? plotAxisInk() : fabBandColour (b);
            const float r = sel ? 10.0f : 9.0f;

            // Live dynamic excursion displacement marker from audio telemetry
            const float dyn = lastTel.bandDynGainDb[static_cast<size_t> (b)];
            if (std::fabs (dyn) > 0.05f && ! bypassedBand)
            {
                const float dy = juce::jlimit (grid.getY() + 4.0f, grid.getBottom() - 4.0f,
                                               dbToY (static_cast<double> (bandValue (b, fp::bGain) * param (fp::gainScaleIndex) + dyn)));
                g.setColour (col);
                g.drawLine (pos.x, pos.y, pos.x, dy, 1.2f);
                g.drawEllipse (pos.x - 4.0f, dy - 4.0f, 8.0f, 8.0f, 1.5f);
            }

            if (sel)
            {
                g.setColour (col.withAlpha (0.85f));
                g.drawEllipse (pos.x - 16.0f, pos.y - 16.0f, 32.0f, 32.0f, 1.15f);
                g.setColour (colour::onContent);
                g.fillEllipse (pos.x - 13.0f, pos.y - 13.0f, 26.0f, 26.0f);
                g.setColour (plotLightRing());
                g.drawEllipse (pos.x - 13.0f, pos.y - 13.0f, 26.0f, 26.0f, 1.6f);
            }
            else if (hot)
            {
                g.setColour (plotLightRing().withAlpha (0.75f));
                g.drawEllipse (pos.x - r - 2.5f, pos.y - r - 2.5f, 2.0f * (r + 2.5f), 2.0f * (r + 2.5f), 1.3f);
            }

            g.setColour (col);
            g.fillEllipse (pos.x - r, pos.y - r, 2.0f * r, 2.0f * r);
            g.setColour (colour::onContent);
            g.drawEllipse (pos.x - r, pos.y - r, 2.0f * r, 2.0f * r, 1.1f);

            g.setColour (textOnColour (col));
            drawFit (g, juce::String (b + 1), { pos.x - r, pos.y - r, 2.0f * r, 2.0f * r },
                     juce::Justification::centred, 10.8f, Weight::semibold, map.s, 6.2f, true);

            if (midiLearn && armedParam >= fp::globalParamCount && (armedParam - fp::globalParamCount) / fp::paramsPerBand == b)
            {
                g.setColour (colour::warning);
                g.drawEllipse (pos.x - 18.0f, pos.y - 18.0f, 36.0f, 36.0f, 1.8f);
            }
        }
    }

    void MrFabPiView::paintPiano (juce::Graphics& g, juce::Rectangle<float> strip)
    {
        g.setColour (colour::pianoWhite);
        g.fillRect (strip);
        const double halfStep = std::pow (2.0, 1.0 / 24.0);
        const double selHz = selBand >= 0 ? static_cast<double> (bandValue (selBand, fp::bFreq)) : 0.0;

        // White key separators & C octave markers (C1..C10 across 20 Hz..20 kHz)
        for (int note = 16; note < 137; ++note)
        {
            const double f = fp::noteFrequency (note);
            const float x = freqToX (f);
            if (x < strip.getX() || x > strip.getRight())
                continue;
            const int semi = ((note % 12) + 12) % 12;
            const bool black = (semi == 1 || semi == 3 || semi == 6 || semi == 8 || semi == 10);
            if (! black)
            {
                g.setColour (colour::pianoBlack.withAlpha (0.35f));
                g.drawLine (x - 3.0f, strip.getY() + 1.0f, x - 3.0f, strip.getBottom() - 1.0f, 0.6f);
                if (semi == 0)
                {
                    g.setColour (colour::pianoBlack);
                    g.setFont (monoFont (7.6f));
                    g.drawText ("C" + juce::String (note / 12 - 1),
                                juce::Rectangle<float> (x - 2.0f, strip.getBottom() - 9.0f, 22.0f, 8.5f),
                                juce::Justification::centredLeft, false);
                }
            }
        }
        // Black keys on top
        for (int note = 16; note < 137; ++note)
        {
            const double f = fp::noteFrequency (note);
            const float x = freqToX (f);
            if (x < strip.getX() + 2.0f || x > strip.getRight() - 2.0f)
                continue;
            const int semi = ((note % 12) + 12) % 12;
            if (semi == 1 || semi == 3 || semi == 6 || semi == 8 || semi == 10)
            {
                g.setColour (colour::pianoBlack);
                g.fillRoundedRectangle (x - 2.6f, strip.getY(), 5.2f, strip.getHeight() * 0.62f, 1.0f);
            }
            if (selHz > 0.0 && selHz >= f / halfStep && selHz < f * halfStep)
            {
                g.setColour (colour::accent);
                g.drawRect (x - 3.0f, strip.getY(), 6.0f, strip.getHeight(), 1.5f);
            }
        }
        g.setColour (cardBorderColour());
        g.drawRect (strip, 0.8f);
    }

    void MrFabPiView::paintMeter (juce::Graphics& g, juce::Rectangle<float> m)
    {
        const auto well = plotWellBg();
        const auto ink = plotAxisInk();
        g.setColour (well);
        g.fillRoundedRectangle (m, 6.0f);
        g.setColour (cardBorderColour());
        g.drawRoundedRectangle (m.reduced (0.5f), 6.0f, 1.0f);

        const float barY = m.getY() + 18.0f;
        const float barH = std::max (60.0f, m.getHeight() - 44.0f);
        const float barW = 12.0f;
        const float barX[2] { m.getX() + 24.0f, m.getX() + 39.0f };
        const float lv[2] { bypassed ? 0.0f : meterL, bypassed ? 0.0f : meterR };
        const float hv[2] { bypassed ? 0.0f : holdL, bypassed ? 0.0f : holdR };
        const float pkDb[2] { peakHoldDbL, peakHoldDbR };

        // dBFS scale ticks on left (0, -6, -12, -18, -24, -36, -48, -60)
        const std::array<int, 8> ticks { 0, 6, 12, 18, 24, 36, 48, 60 };
        g.setColour (ink);
        for (int d : ticks)
        {
            const float y = barY + (static_cast<float> (d) / 60.0f) * barH;
            drawFit (g, d == 0 ? juce::String ("0") : (minusChar() + juce::String (d)),
                     { m.getX() + 1.0f, y - 5.0f, 20.0f, 10.0f }, juce::Justification::centredRight, 9.2f, Weight::medium, map.s, 6.5f, true);
        }

        // Segmented vertical LED bars (L and R)
        for (int c = 0; c < 2; ++c)
        {
            const juce::Rectangle<float> bar (barX[c], barY, barW, barH);
            g.setColour (colour::pianoBlack.brighter (0.10f));
            g.fillRoundedRectangle (bar, 2.0f);

            const float h = barH * juce::jlimit (0.0f, 1.0f, lv[c]);
            if (h > 0.5f)
            {
                juce::ColourGradient grad (colour::meterLow, 0.0f, bar.getBottom(), colour::meterHigh, 0.0f, bar.getY(), false);
                grad.addColour (0.35, colour::meterLow.interpolatedWith (colour::meterMid, 0.35f));
                grad.addColour (0.72, colour::meterMid);
                g.setGradientFill (grad);
                g.fillRect (bar.getX(), bar.getBottom() - h, bar.getWidth(), h);
            }

            // Horizontal dark segment cuts
            g.setColour (well);
            for (float sy = barY; sy <= barY + barH; sy += 3.6f)
                g.drawLine (bar.getX(), sy, bar.getRight(), sy, 1.0f);

            // Peak hold cap (distinct overload color when > 0 dBFS)
            if (hv[c] > 0.01f)
            {
                const bool over = pkDb[c] > 0.0f;
                const float py = juce::jlimit (bar.getY(), bar.getBottom() - 2.0f, bar.getBottom() - barH * juce::jlimit (0.0f, 1.0f, hv[c]));
                g.setColour (over ? colour::danger : sumGoldColour (true));
                g.fillRect (bar.getX(), py, bar.getWidth(), 2.0f);
            }

            g.setColour (ink);
            drawFit (g, c == 0 ? "L" : "R", { bar.getX(), bar.getBottom() + 4.0f, bar.getWidth(), 14.0f },
                     juce::Justification::centred, 10.2f, Weight::semibold, map.s, 7.0f);
        }
    }

    void MrFabPiView::paintCanvas (juce::Graphics& g, juce::Rectangle<float> plot)
    {
        rebuildStaticGridCache();
        const auto grid = gridRect();
        const auto well = plotWellBg();
        const auto ink = plotAxisInk();

        // Recessed dark plot card (stays dark in light themes)
        g.setColour (well);
        g.fillRoundedRectangle (plot, 6.0f);
        g.setColour (cardBorderColour());
        g.drawRoundedRectangle (plot.reduced (0.5f), 6.0f, 1.0f);

        // Subtle gradient inside data area
        {
            juce::ColourGradient scr (plotScreenTop(), 0.0f, grid.getY(), plotScreenBot(), 0.0f, grid.getBottom(), false);
            g.setGradientFill (scr);
            g.fillRect (grid);
        }

        // Cached static grid lines
        g.setColour (plotGridMinor());
        g.strokePath (cachedGridMinor, juce::PathStrokeType (0.65f));
        g.setColour (plotGridMajor());
        g.strokePath (cachedGridMajor, juce::PathStrokeType (0.85f));
        g.setColour (plotZeroLine());
        g.strokePath (cachedGridZero, juce::PathStrokeType (1.05f));

        // dB axis labels outside data area (left)
        const double R = rangeDb();
        g.setColour (ink);
        for (int k = -4; k <= 4; ++k)
        {
            if (R <= 3.1 && (k % 2 != 0))
                continue;
            const double val = R * static_cast<double> (k) / 4.0;
            const float y = juce::jlimit (grid.getY() + 6.0f, grid.getBottom() - 4.0f, dbToY (val));
            const juce::String txt = (k == 0) ? juce::String ("0") : formatDb (val, (std::fabs (val - std::round (val)) > 0.05) ? 1 : 0);
            drawFit (g, txt, { plot.getX() + 1.0f, y - 6.5f, 26.0f, 13.0f }, juce::Justification::centredRight, 10.2f, Weight::medium, map.s, 7.0f, true);
        }

        // Frequency axis labels outside data area (bottom)
        const std::array<double, 10> majorFreqs { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 };
        for (const double f : majorFreqs)
        {
            const float x = freqToX (f);
            const juce::String lbl = f >= 1000.0 ? (juce::String (static_cast<int> (f / 1000.0)) + "k") : juce::String (static_cast<int> (f));
            drawFit (g, lbl, { x - 18.0f, grid.getBottom() + 3.0f, 36.0f, 14.0f }, juce::Justification::centred, 10.5f, Weight::medium, map.s, 7.0f, true);
        }

        // Clipped plot layers: analyzer -> individual bands & dynamic limits -> gold total -> sketch
        g.saveState();
        g.reduceClipRegion (grid.toNearestInt());
        paintSpectrum (g, grid);
        paintCurves (g, grid);
        if (sketchPts.size() > 1)
        {
            juce::Path sp;
            for (size_t i = 0; i < sketchPts.size(); ++i)
                if (i == 0) sp.startNewSubPath (sketchPts[i]); else sp.lineTo (sketchPts[i]);
            g.setColour (colour::accent);
            g.strokePath (sp, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.restoreState();

        // Piano overlay inside bottom of data area
        if (param (fp::pianoVisibleIndex) >= 0.5f)
            paintPiano (g, pianoRect());

        // Grab markers
        if (grabMode)
        {
            const auto hots = frozenHots.empty() ? hotSpots() : frozenHots;
            for (const auto& h : hots)
            {
                const float x = freqToX (h.hz);
                const float tagY = (x > grid.getX() + 365.0f) ? (grid.getY() + 10.0f) : (grid.getY() + 38.0f);
                g.setColour (colour::warning);
                g.drawLine (x, tagY + 14.0f, x, grid.getBottom(), 1.0f);
                const juce::Rectangle<float> tag (x - 24.0f, tagY, 48.0f, 15.0f);
                g.fillRoundedRectangle (tag, 4.0f);
                g.setColour (textOnColour (colour::warning));
                drawFit (g, formatHzShort (h.hz), tag, juce::Justification::centred, 9.6f, Weight::semibold, map.s, 6.8f, true);
            }
        }

        // Status/mode hint pill inside top-left of data area
        juce::String hint;
        bool warnHint = false;
        if (entryErrorText.isNotEmpty()) { hint = entryErrorText; warnHint = true; }
        else if (sketchMode) hint = "Draw left to right " + dotChar() + " Backtrack to erase " + dotChar() + " Release to fit";
        else if (grabMode) hint = "Choose a peak to add a corrective bell";
        else if (midiLearn) { hint = armedParam >= 0 ? "MIDI Learn: move a controller now" : "MIDI Learn: click a band or dial to map"; warnHint = true; }
        else if (isSidechainMissing()) { hint = "External sidechain signal missing"; warnHint = true; }
        else if (areDynamicsSuspended()) { hint = "Dynamics & spectral suspended in Linear Very High / Maximum"; warnHint = true; }

        if (hint.isNotEmpty())
        {
            const juce::Rectangle<float> hb (grid.getX() + 11.0f, grid.getY() + 9.0f, 340.0f, 24.0f);
            g.setColour (well.brighter (0.10f).withAlpha (0.94f));
            g.fillRoundedRectangle (hb, 5.0f);
            g.setColour (warnHint ? colour::warning : cardBorderColour());
            g.drawRoundedRectangle (hb.reduced (0.5f), 5.0f, 1.0f);
            g.setColour (warnHint ? colour::warning : plotLightRing());
            drawFit (g, hint, hb.reduced (10.0f, 0.0f), juce::Justification::centredLeft, 11.2f, Weight::semibold, map.s, 7.2f);
        }

        // Band handles painted LAST
        paintNodes (g, grid);

        // Hover cursor readout (frequency, dB, note)
        if (hoverInPlot && ! sketchMode && entry == nullptr)
        {
            const double f = xToFreq (hoverPlotDesign.x);
            const double d = yToDb (hoverPlotDesign.y);
            const auto note = fp::noteNameForFrequency (f);
            const juce::String txt = formatHz (f) + " " + dotChar() + " " + formatDb (d) + " dB " + dotChar() + " " + juce::String (note);
            const float bx = juce::jlimit (grid.getX() + 8.0f, grid.getRight() - 168.0f, hoverPlotDesign.x - 80.0f);
            const float by = hoverPlotDesign.y > grid.getBottom() - 40.0f ? hoverPlotDesign.y - 30.0f : hoverPlotDesign.y + 14.0f;
            const juce::Rectangle<float> cb (bx, by, 160.0f, 20.0f);
            g.setColour (colour::panel.withAlpha (0.94f));
            g.fillRoundedRectangle (cb, 5.0f);
            g.setColour (cardBorderColour());
            g.drawRoundedRectangle (cb.reduced (0.5f), 5.0f, 1.0f);
            g.setColour (colour::text);
            drawFit (g, txt, cb.reduced (6.0f, 0.0f), juce::Justification::centred, 10.2f, Weight::medium, map.s, 7.0f, true);
        }
    }

    void MrFabPiView::paintFooterDecor (juce::Graphics& g)
    {
        const float fy = layoutMetrics.footY;
        g.setColour (cardBorderColour());
        g.drawLine (12.0f, fy, 948.0f, fy, 1.0f);
        g.drawLine (309.0f, fy + 12.0f, 309.0f, fy + 32.0f, 1.0f);

        // Peak readout pill (x=656, w=144, h=28)
        const juce::Rectangle<float> pkBox (656.0f, fy + 8.0f, 144.0f, 27.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (pkBox, 5.0f);
        g.setColour (cardBorderColour());
        g.drawRoundedRectangle (pkBox.reduced (0.5f), 5.0f, 1.0f);

        const float maxDb = std::max (peakHoldDbL, peakHoldDbR);
        juce::String pkText;
        juce::Colour pkInk = colour::textDim;
        if (bypassed)
        {
            pkText = "Bypassed";
            pkInk = readableOn (colour::canvas);
        }
        else if (maxDb <= -90.0f)
        {
            pkText = "Peak " + minusChar() + infChar() + " dB";
            pkInk = readableOn (colour::canvas);
        }
        else
        {
            pkText = "Peak " + formatDb (maxDb, 1) + " dB";
            pkInk = maxDb > 0.0f ? colour::danger
                                 : (contrastOf (colour::success, colour::canvas) >= 4.5 ? colour::success : accentOn (colour::canvas, 4.5));
        }
        g.setColour (pkInk);
        drawFit (g, pkText, pkBox.reduced (6.0f, 0.0f), juce::Justification::centred, 11.8f, Weight::semibold, map.s, 7.5f, true);
    }

    void MrFabPiView::paintBody (juce::Graphics& g)
    {
        // Graph panel card
        const juce::Rectangle<float> graphCard (12.0f, layoutMetrics.graphY, 936.0f, layoutMetrics.graphH);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (graphCard, 10.0f);
        g.setColour (cardBorderColour());
        g.drawRoundedRectangle (graphCard.reduced (0.5f), 10.0f, 1.0f);

        paintGraphHeader (g);
        paintCanvas (g, plotRect());
        paintMeter (g, meterRect());
        paintFooterDecor (g);
    }

    void MrFabPiView::paint (juce::Graphics& g)
    {
        g.fillAll (colour::canvas);
        const float W = static_cast<float> (getWidth()), H = static_cast<float> (getHeight());
        if (! map.compact)
        {
            g.saveState();
            g.addTransform (juce::AffineTransform::scale (map.s).translated (map.ox, map.oy));
            g.setColour (colour::panel);
            g.fillRoundedRectangle (1.0f, 1.0f, 958.0f, layoutMetrics.designH - 2.0f, 14.0f);
            g.setColour (controlBorderColour());
            g.drawRoundedRectangle (1.0f, 1.0f, 958.0f, layoutMetrics.designH - 2.0f, 14.0f, 1.2f);
            paintHeader (g);
            paintBody (g);
            g.restoreState();
        }
        else
        {
            g.setColour (colour::panel);
            g.fillRoundedRectangle (0.5f, 0.5f, W - 1.0f, H - 1.0f, 8.0f);
            g.setColour (controlBorderColour());
            g.drawRoundedRectangle (0.5f, 0.5f, W - 1.0f, H - 1.0f, 8.0f, 1.0f);
            paintHeader (g);
            g.saveState();
            g.addTransform (juce::AffineTransform::scale (map.s).translated (map.ox, map.oy - map.yTop * map.s));
            paintBody (g);
            g.restoreState();
        }
    }

    void MrFabPiView::paintOverChildren (juce::Graphics& g)
    {
        if (! draggingScale)
            return;
        const auto badge = juce::Rectangle<float> (static_cast<float> (getWidth()) - 84.0f, static_cast<float> (getHeight()) - 34.0f, 56.0f, 20.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (badge, ui::size::radiusSmall);
        g.setColour (textOnColour (colour::accent));
        g.setFont (monoFont (10.0f));
        g.drawText (juce::String (juce::roundToInt (liveDragScale * 100.0f)) + "%", badge.toNearestInt(), juce::Justification::centred, false);
    }

    // -----------------------------------------------------------------------------------------
    // Mouse and keyboard
    void MrFabPiView::mouseMove (const juce::MouseEvent& e)
    {
        const auto p = toDesign (e.position);
        const bool inGrid = gridRect().contains (p);
        const int hb = gridRect().expanded (8.0f).contains (p) ? hitBand (p) : -1;
        hoverPlotDesign = p;
        const bool hoverChanged = (hb != hoverBand) || (inGrid != hoverInPlot) || inGrid;
        hoverBand = hb;
        hoverInPlot = inGrid;
        if (hoverChanged)
            repaint (map.rect (22.0f, layoutMetrics.plotY, 848.0f, layoutMetrics.plotH));
        setMouseCursor (hb >= 0 ? juce::MouseCursor::PointingHandCursor
                                : (sketchMode ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor));
    }

    void MrFabPiView::mouseExit (const juce::MouseEvent&)
    {
        if (hoverBand != -1 || hoverInPlot)
        {
            hoverBand = -1;
            hoverInPlot = false;
            repaint();
        }
    }

    void MrFabPiView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        const auto p = toDesign (e.position);
        const auto grid = gridRect();

        // Click on Sum legend cycles placement filter when mixed placements exist
        if (juce::Rectangle<float> (348.0f, layoutMetrics.toolbarY, 108.0f, layoutMetrics.toolbarH).contains (p))
        {
            cycleInspectPlacement();
            return;
        }
        // Click on "N / 24 bands" opens accessible band jump list (great for overlapping handles & compact mode)
        if (juce::Rectangle<float> (456.0f, layoutMetrics.toolbarY, 102.0f, layoutMetrics.toolbarH).contains (p))
        {
            showBandJumpMenu();
            return;
        }

        if (e.mods.isPopupMenu())
        {
            if (grid.expanded (8.0f).contains (p))
            {
                const int hb = hitBand (p);
                if (hb >= 0) { showBandMenu (hb); return; }
            }
            showScaleMenu (*this);
            return;
        }

        drag = Drag::none;
        dragGesture = false;

        if (param (fp::pianoVisibleIndex) >= 0.5f && pianoRect().contains (p))
        {
            const double hz = snapFreqRaw (xToFreq (p.x));
            if (selBand >= 0 && bandExists (selBand))
                setBandValue (selBand, fp::bFreq, static_cast<float> (hz), true);
            else
                (void) addBandAt (hz, 0.0, true, 0);
            return;
        }

        if (! grid.expanded (8.0f).contains (p))
            return;

        if (sketchMode)
        {
            drag = Drag::sketch;
            sketchPts.clear();
            sketchPts.push_back ({ juce::jlimit (grid.getX(), grid.getRight(), p.x),
                                   juce::jlimit (grid.getY(), grid.getBottom(), p.y) });
            return;
        }
        if (grabMode)
        {
            if (frozenHots.empty())
                frozenHots = hotSpots();
            for (const auto& h : frozenHots)
                if (std::fabs (freqToX (h.hz) - p.x) < 18.0f)
                {
                    grabHot = h;
                    drag = Drag::grab;
                    dragStartDesign = p;
                    return;
                }
            // Fallback: pick strongest nearby spectral bin at pointer
            grabHot = { xToFreq (p.x), -20.0f };
            drag = Drag::grab;
            dragStartDesign = p;
            return;
        }

        const int hb = hitBand (p);
        if (hb >= 0)
        {
            if (midiLearn)
            {
                armActive = e.mods.isShiftDown();
                midiArm (fp::bandParam (hb, fp::bGain));
                selectBand (hb);
                return;
            }
            selectBand (hb);
            drag = Drag::node;
            dragBand = hb;
            dragStartDesign = p;
            dragOffset = p - clampedNodePosition (hb);
            dragStartFreq = bandValue (hb, fp::bFreq);
            dragStartGain = bandValue (hb, fp::bGain);
            return;
        }
    }

    void MrFabPiView::mouseDrag (const juce::MouseEvent& e)
    {
        const auto p = toDesign (e.position);
        const auto grid = gridRect();
        if (drag == Drag::sketch)
        {
            const float x = juce::jlimit (grid.getX(), grid.getRight(), p.x);
            const float y = juce::jlimit (grid.getY(), grid.getBottom(), p.y);
            while (! sketchPts.empty() && sketchPts.back().x > x)
                sketchPts.pop_back();
            sketchPts.push_back ({ x, y });
            repaint (map.rect (22.0f, layoutMetrics.plotY, 848.0f, layoutMetrics.plotH));
            return;
        }
        if (drag == Drag::grab)
        {
            dragStartDesign = p;
            repaint (map.rect (22.0f, layoutMetrics.plotY, 848.0f, layoutMetrics.plotH));
            return;
        }
        if (drag != Drag::node || dragBand < 0 || ! bandExists (dragBand))
            return;

        const auto shape = static_cast<fp::Shape> (juce::jlimit (0, 9, juce::roundToInt (bandValue (dragBand, fp::bShape))));
        const bool gains = shape == fp::Shape::bell || shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf
                           || shape == fp::Shape::tiltShelf || shape == fp::Shape::flatTilt;
        const bool shelfHalfAnchor = (shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf);
        const bool fine = e.mods.isShiftDown();
        const bool freqOnly = e.mods.isAltDown() && param (fp::pianoVisibleIndex) < 0.5f;
        const bool gainOnly = e.mods.isCtrlDown() || e.mods.isCommandDown();
        double newF = dragStartFreq, newG = dragStartGain;
        if (! gainOnly)
        {
            const float curX = clampedNodePosition (dragBand).x;
            const float x = fine ? curX + (p.x - dragOffset.x - curX) * 0.14f : (p.x - dragOffset.x);
            newF = juce::jlimit (10.0, 30000.0, snapFreq (xToFreq (x)));
        }
        if (gains && ! freqOnly)
        {
            const double scale = std::max (0.05, static_cast<double> (param (fp::gainScaleIndex)));
            const double anchorMul = shelfHalfAnchor ? 2.0 : 1.0;
            const double raw = (yToDb (p.y - dragOffset.y) * anchorMul) / scale;
            newG = fine ? dragStartGain + (raw - dragStartGain) * 0.14 : raw;
            newG = juce::jlimit (-30.0, 30.0, newG);
        }
        if (! dragGesture)
        {
            dragGesture = true;
            beginGesture (fp::bandParam (dragBand, fp::bFreq), true);
            beginGesture (fp::bandParam (dragBand, fp::bGain), true);
        }
        std::vector<std::pair<int, float>> ch { { fp::bandParam (dragBand, fp::bFreq), static_cast<float> (newF) } };
        if (gains)
            ch.push_back ({ fp::bandParam (dragBand, fp::bGain), static_cast<float> (newG) });
        setParams (ch, false);
        syncModel();
        layoutPill();
        repaint (map.rect (12.0f, layoutMetrics.graphY, 936.0f, layoutMetrics.graphH));
    }

    void MrFabPiView::mouseUp (const juce::MouseEvent& e)
    {
        const auto p = toDesign (e.position);
        if (drag == Drag::sketch)
        {
            commitSketch();
            sketchMode = false;
            syncControls();
        }
        else if (drag == Drag::grab)
        {
            const double cutDb = (std::abs (p.y - dragStartDesign.y) < 4.0f) ? -std::min (3.0, rangeDb() * 0.4) : yToDb (p.y);
            commitGrab (grabHot, cutDb);
            frozenHots.clear();
            grabMode = false;
            setChoice (fp::analyzerFreezeIndex, 0.0f);
            syncControls();
        }
        else if (drag == Drag::node && dragGesture && dragBand >= 0)
        {
            beginGesture (fp::bandParam (dragBand, fp::bFreq), false);
            beginGesture (fp::bandParam (dragBand, fp::bGain), false);
        }
        drag = Drag::none;
        dragGesture = false;
        dragBand = -1;
        repaint();
    }

    void MrFabPiView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu())
            return;
        const auto p = toDesign (e.position);
        const auto grid = gridRect();
        if (! grid.contains (p) || sketchMode || grabMode)
            return;
        const int hb = hitBand (p);
        if (hb >= 0)
        {
            selectBand (hb);
            openBandSettingsOverlay (hb);
            return;
        }
        const double gain = (param (fp::pianoVisibleIndex) >= 0.5f && pianoRect().contains (p)) ? 0.0 : yToDb (p.y);
        (void) addBandAt (xToFreq (p.x), gain, true, 0);
    }

    void MrFabPiView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (w.deltaY == 0.0f)
            return;
        const auto p = toDesign (e.position);
        if (! gridRect().expanded (8.0f).contains (p))
            return;
        int b = hitBand (p);
        if (b < 0)
            b = selBand;
        if (b < 0 || ! bandExists (b))
            return;
        const float dir = w.deltaY > 0.0f ? 1.0f : -1.0f;
        if (e.mods.isShiftDown())
        {
            beginGesture (fp::bandParam (b, fp::bSlope), true);
            setBandValue (b, fp::bSlope, juce::jlimit (0.0f, 97.0f, bandValue (b, fp::bSlope) + dir * 6.0f), false);
            beginGesture (fp::bandParam (b, fp::bSlope), false);
        }
        else
        {
            beginGesture (fp::bandParam (b, fp::bQ), true);
            setBandValue (b, fp::bQ, juce::jlimit (0.025f, 40.0f, bandValue (b, fp::bQ) * std::pow (2.0f, dir * 0.15f)), false);
            beginGesture (fp::bandParam (b, fp::bQ), false);
        }
        syncModel();
        repaint();
    }

    bool MrFabPiView::keyPressed (const juce::KeyPress& k)
    {
        const int code = k.getKeyCode();
        if (code == juce::KeyPress::escapeKey)
        {
            if (isAnyOverlayOpen())
            {
                closeOverlays();
                return true;
            }
            if (entry != nullptr)
            {
                dismissTextEntry();
                return true;
            }
            if (fullScreenActive)
            {
                toggleFullScreen();
                return true;
            }
            if (auto* top = getTopLevelComponent())
                if (auto* peer = top->getPeer())
                    if (peer->isFullScreen())
                    {
                        toggleFullScreen();
                        return true;
                    }
            if (sketchMode || grabMode || midiLearn || hasEqMatchPreview())
            {
                sketchPts.clear();
                sketchMode = grabMode = midiLearn = false;
                armedParam = -1;
                cancelEqMatchPreview();
                syncControls();
                return true;
            }
            return false;
        }

        if (entry != nullptr || isAnyOverlayOpen())
            return false;

        if (code == juce::KeyPress::F1Key)
        {
            openHelpOverlay();
            return true;
        }
        if (selBand < 0 || ! bandExists (selBand))
        {
            if (code == juce::KeyPress::tabKey && firstBandOn() >= 0)
            {
                selectBand (firstBandOn());
                return true;
            }
            return false;
        }
        const bool shift = k.getModifiers().isShiftDown();
        if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
        {
            removeBand (selBand);
            return true;
        }
        if (code == juce::KeyPress::tabKey)
        {
            cycleSelectedBand (shift ? -1 : 1);
            return true;
        }
        if (code == juce::KeyPress::returnKey)
        {
            openBandSettingsOverlay (selBand);
            return true;
        }
        if (k.getTextCharacter() == 's' || k.getTextCharacter() == 'S')
        {
            toggleSolo (selBand);
            return true;
        }
        const int b = selBand;
        if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey)
        {
            const float dir = code == juce::KeyPress::rightKey ? 1.0f : -1.0f;
            beginGesture (fp::bandParam (b, fp::bFreq), true);
            setBandValue (b, fp::bFreq, juce::jlimit (10.0f, 30000.0f, bandValue (b, fp::bFreq) * std::pow (2.0f, dir * (shift ? 1.0f / 120.0f : 1.0f / 12.0f))), false);
            beginGesture (fp::bandParam (b, fp::bFreq), false);
            return true;
        }
        if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
        {
            const float dir = code == juce::KeyPress::upKey ? 1.0f : -1.0f;
            beginGesture (fp::bandParam (b, fp::bGain), true);
            setBandValue (b, fp::bGain, juce::jlimit (-30.0f, 30.0f, bandValue (b, fp::bGain) + dir * (shift ? 0.1f : 0.5f)), false);
            beginGesture (fp::bandParam (b, fp::bGain), false);
            return true;
        }
        return false;
    }
}
