#include "MrSootherView.h"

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
    namespace sd = dsp::mrSoother;

    namespace
    {
        constexpr float kPi = static_cast<float> (std::numbers::pi);
        constexpr int kPts = sd::spectrumPoints;

        // Plot geometry in 960 x 646 logical coordinates (exact v5.1 specification)
        constexpr float kPlotX = 54.0f;
        constexpr float kPlotY = 126.0f;
        constexpr float kPlotW = 632.0f;
        constexpr float kPlotH = 170.0f;
        constexpr float kPlotZeroY = 211.0f;
        constexpr float kPlotHalfH = 85.0f;

        // Header coordinate scale factor from v5.1 reference (960 / 860 = 1.116279)
        constexpr float kHdrScale = 1.11627907f;

        // Band inspector field positions (x and w for Shape, Frequency, Sensitivity, Q, Slope, Focus)
        constexpr std::array<float, 6> kFieldX { 110.0f, 252.0f, 378.0f, 504.0f, 600.0f, 726.0f };
        constexpr std::array<float, 6> kFieldW { 130.0f, 114.0f, 114.0f,  84.0f, 114.0f, 108.0f };

        // Six main dial x centers at y = 535, r = 29
        constexpr std::array<float, 6> kDialX { 73.0f, 192.0f, 311.0f, 429.0f, 548.0f, 667.0f };
        constexpr float kDialY = 535.0f;
        constexpr float kDialR = 29.0f;

        // Unicode glyphs built at runtime so every byte of this file stays pure ASCII.
        [[nodiscard]] juce::String dotChar()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b7)); }
        [[nodiscard]] juce::String arrowChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2192)); }
        [[nodiscard]] juce::String minusChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2212)); }
        [[nodiscard]] juce::String plusMinusChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b1)); }
        [[nodiscard]] juce::String starChar (bool on) { return juce::String::charToString (static_cast<juce::juce_wchar> (on ? 0x2605 : 0x2606)); }
        [[nodiscard]] juce::String caretChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x25be)); }
        [[nodiscard]] juce::String infChar()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x221e)); }

        constexpr std::array<const char*, 8> kShapeNames {
            "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Band Pass", "Band Reject", "Tilt"
        };
        constexpr std::array<int, 5> kRanges { 3, 6, 9, 12, 18 };
        constexpr const char* kFavouritesKey = "mrSootherFavourites";
        constexpr const char* kDefaultPresetKey = "mrSootherDefaultPreset";

        // -----------------------------------------------------------------------------------------
        // Token-only semantic colour helpers (zero hardcoded colours; adapts to all 14+ Looks)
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
        [[nodiscard]] juce::Colour readableOn (juce::Colour bg) noexcept
        {
            return contrastOf (colour::textDim, bg) >= 4.5 ? colour::textDim : colour::text;
        }
        [[nodiscard]] juce::Colour contentOn (juce::Colour c, juce::Colour bg) noexcept
        {
            return contrastOf (c, bg) >= 3.0 ? c : colour::text;
        }
        [[nodiscard]] juce::Colour chassisBase() noexcept { return colour::panel; }
        [[nodiscard]] juce::Colour cardSurface() noexcept { return colour::raised; }
        [[nodiscard]] juce::Colour plotSurface() noexcept { return colour::canvas; }
        [[nodiscard]] juce::Colour hairLine() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, currentLook().dark ? 0.19f : 0.16f);
        }
        [[nodiscard]] juce::Colour strongStroke() noexcept
        {
            return colour::raised.interpolatedWith (colour::text, currentLook().dark ? 0.27f : 0.24f);
        }
        [[nodiscard]] juce::Colour aquaToken() noexcept
        {
            return currentLook().dark
                ? colour::band5.interpolatedWith (colour::band4, 0.38f)
                : colour::band4.interpolatedWith (colour::band5, 0.45f);
        }
        [[nodiscard]] juce::Colour purpleToken() noexcept { return colour::band2; }
        [[nodiscard]] juce::Colour blueToken() noexcept   { return colour::band3; }
        [[nodiscard]] juce::Colour roseToken() noexcept   { return colour::band7; }
        [[nodiscard]] juce::Colour goldToken() noexcept   { return colour::warning; }

        [[nodiscard]] juce::Colour bandTint (int band) noexcept
        {
            switch (band & 7)
            {
                case 0: return aquaToken();
                case 1: return purpleToken();
                case 2: return blueToken();
                case 3: return roseToken();
                case 4: return goldToken();
                case 5: return colour::accent;
                case 6: return colour::band4;
                default: return colour::success;
            }
        }

        // Cached Tabler outline paths for icons not in TablerIcons.h (24x24 grid, MIT licensed)
        [[nodiscard]] const juce::Path& waveSinePath()
        {
            static const juce::Path p = juce::Drawable::parseSVGPath (
                "M21 12h-2c-.894 0 -1.662 -.857 -1.761 -2c-.296 -3.45 -.749 -6 -2.749 -6s-2.5 3.582 -2.5 8s-.5 8 -2.5 8s-2.452 -2.547 -2.749 -6c-.1 -1.147 -.867 -2 -1.763 -2h-2");
            return p;
        }
        [[nodiscard]] const juce::Path& listDetailsPath()
        {
            static const juce::Path p = juce::Drawable::parseSVGPath (
                "M13 5h8 M13 9h5 M13 15h8 M13 19h5 M3 5a1 1 0 0 1 1 -1h4a1 1 0 0 1 1 1v4a1 1 0 0 1 -1 1h-4a1 1 0 0 1 -1 -1l0 -4 M3 15a1 1 0 0 1 1 -1h4a1 1 0 0 1 1 1v4a1 1 0 0 1 -1 1h-4a1 1 0 0 1 -1 -1l0 -4");
            return p;
        }
        [[nodiscard]] const juce::Path& saveIconPath()
        {
            static const juce::Path p = juce::Drawable::parseSVGPath (
                "M5 3h12l4 4v12a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2Z M8 3v6h8V3 M7 21v-8h10v8");
            return p;
        }
        [[nodiscard]] const juce::Path& infoCirclePath()
        {
            static const juce::Path p = juce::Drawable::parseSVGPath (
                "M3 12a9 9 0 1 0 18 0a9 9 0 0 0 -18 0 M12 9h.01 M11 12h1v4h1");
            return p;
        }
        [[nodiscard]] const juce::Path& chevronDownPath()
        {
            static const juce::Path p = juce::Drawable::parseSVGPath ("M6 9l6 6l6 -6");
            return p;
        }

        void drawSvg24 (juce::Graphics& g, const juce::Path& src, juce::Rectangle<float> box, juce::Colour col, float strokeW = 1.8f)
        {
            const float sc = std::min (box.getWidth(), box.getHeight()) / 24.0f;
            const float ox = box.getCentreX() - 12.0f * sc;
            const float oy = box.getCentreY() - 12.0f * sc;
            auto xform = juce::AffineTransform::scale (sc).translated (ox, oy);
            g.setColour (col);
            g.strokePath (src, juce::PathStrokeType (std::max (0.85f, strokeW * sc),
                                                     juce::PathStrokeType::curved,
                                                     juce::PathStrokeType::rounded), xform);
        }

        void drawCurvedUndoArrow (juce::Graphics& g, float cx, float cy, bool isRedo, juce::Colour col)
        {
            juce::Path p;
            const float dir = isRedo ? -1.0f : 1.0f;
            p.startNewSubPath (cx - 7.0f * dir, cy - 2.0f);
            p.lineTo (cx - 1.0f * dir, cy - 8.0f);
            p.startNewSubPath (cx - 7.0f * dir, cy - 2.0f);
            p.lineTo (cx - 1.0f * dir, cy + 4.0f);
            p.startNewSubPath (cx - 7.0f * dir, cy - 2.0f);
            p.lineTo (cx + 2.0f * dir, cy - 2.0f);
            p.quadraticTo (cx + 9.0f * dir, cy - 2.0f, cx + 9.0f * dir, cy + 6.0f);
            g.setColour (col);
            g.strokePath (p, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        [[nodiscard]] const dsp::ParamSpec* specAt (int i)
        {
            const auto& sp = sd::specs();
            return (i >= 0 && static_cast<size_t> (i) < sp.size()) ? &sp[static_cast<size_t> (i)] : nullptr;
        }
        [[nodiscard]] bool isChoiceLike (int i)
        {
            const auto* sp = specAt (i);
            return sp != nullptr && (dsp::choiceCount (*sp) > 0 || sp->toggle);
        }
        [[nodiscard]] float sanitizeParam (int i, float v)
        {
            const auto* sp = specAt (i);
            if (sp == nullptr)
                return 0.0f;
            if (! std::isfinite (v))
                v = sp->defaultValue;
            v = juce::jlimit (sp->min, sp->max, v);
            if (isChoiceLike (i))
                v = std::round (v);
            return v;
        }
        [[nodiscard]] std::map<std::string, float> captureParams (const model::Effect& e)
        {
            std::map<std::string, float> out;
            int idx = 0;
            for (const auto& sp : sd::specs())
            {
                const auto it = e.params.find (sp.id);
                out[sp.id] = sanitizeParam (idx, it != e.params.end() ? it->second : sp.defaultValue);
                ++idx;
            }
            return out;
        }
        [[nodiscard]] bool soundEqual (const std::map<std::string, float>& a, const std::map<std::string, float>& b)
        {
            for (const auto& sp : sd::specs())
            {
                const auto ia = a.find (sp.id);
                const auto ib = b.find (sp.id);
                const float va = ia != a.end() ? ia->second : sp.defaultValue;
                const float vb = ib != b.end() ? ib->second : sp.defaultValue;
                if (std::fabs (va - vb) > 1.0e-3f * std::max (1.0f, std::fabs (vb)))
                    return false;
            }
            return true;
        }

        [[nodiscard]] juce::String formatHzText (double hz)
        {
            if (hz >= 1000.0)
            {
                const double khz = std::round (hz / 10.0) / 100.0;
                juce::String s = juce::String (khz, 2);
                if (s.endsWith ("0") && ! s.endsWith (".0"))
                    s = s.dropLastCharacters (1);
                if (s.endsWith (".0"))
                    s = s.dropLastCharacters (2);
                return s + " kHz";
            }
            return juce::String (juce::roundToInt (hz)) + " Hz";
        }

        [[nodiscard]] juce::String formatSignedDb (double db, int decimals = 1)
        {
            if (db < -99.0)
                return minusChar() + infChar() + " dB";
            const double p10 = std::pow (10.0, decimals);
            double r = std::round (db * p10) / p10;
            if (std::fabs (r) < 0.049)
                r = 0.0;
            const juce::String prefix = r > 0.0 ? "+" : (r < 0.0 ? minusChar() : juce::String());
            return prefix + juce::String (std::fabs (r), decimals) + " dB";
        }

        [[nodiscard]] juce::String formatSignedOct (double oct)
        {
            double r = std::round (oct * 100.0) / 100.0;
            if (std::fabs (r) < 0.005)
                r = 0.0;
            const juce::String prefix = r > 0.0 ? "+" : (r < 0.0 ? minusChar() : juce::String());
            return prefix + juce::String (std::fabs (r), 2) + " oct";
        }

        [[nodiscard]] bool parseNumericInput (const juce::String& raw, int paramIndex, double& outValue)
        {
            auto s = raw.trim().toLowerCase();
            s = s.replace (minusChar(), "-");
            if (paramIndex == sd::maxCutDbIndex && (s == "off" || s == "none"))
            {
                outValue = 0.0;
                return true;
            }
            if (const auto* sp = specAt (paramIndex); sp != nullptr && dsp::choiceCount (*sp) > 0)
            {
                for (int ci = 0; ci < dsp::choiceCount (*sp); ++ci)
                {
                    if (juce::String::fromUTF8 (dsp::choiceName (*sp, static_cast<float> (ci)).c_str()).toLowerCase() == s)
                    {
                        outValue = static_cast<double> (ci);
                        return true;
                    }
                }
            }
            const bool isKhz = s.contains ("khz") || s.endsWithChar ('k');
            const bool isSec = (paramIndex == sd::attackMsIndex || paramIndex == sd::releaseMsIndex)
                            && s.endsWith ("s") && ! s.endsWith ("ms");
            s = s.replace ("db/oct", "").replace ("khz", "").replace ("hz", "")
                 .replace ("db", "").replace ("ms", "").replace ("oct", "")
                 .replace ("%", "").replace ("+", "").trim();
            if (s.endsWithChar ('k'))
                s = s.dropLastCharacters (1).trim();
            if (isSec && s.endsWithChar ('s'))
                s = s.dropLastCharacters (1).trim();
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
            if (isKhz)
                outValue = v * 1000.0;
            else if (isSec)
                outValue = v * 1000.0;
            else
                outValue = v;
            return true;
        }

        void drawFit (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification just,
                      float px, Weight weight, float uiScale, float minDevicePx = 8.0f, bool mono = false)
        {
            if (text.isEmpty() || r.getWidth() < 4.0f)
                return;
            const float floorPx = minDevicePx / std::max (0.05f, uiScale);
            float h = std::max (px, floorPx);
            auto make = [&] (float height) { return mono ? monoFont (height) : font (height, weight); };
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

        [[nodiscard]] double toNorm (const dsp::ParamSpec& sp, double v) noexcept
        {
            const double lo = sp.min, hi = sp.max;
            if (hi <= lo)
                return 0.0;
            if (sp.logarithmic && lo > 0.0)
                return juce::jlimit (0.0, 1.0, std::log (std::max (v, lo) / lo) / std::log (hi / lo));
            return juce::jlimit (0.0, 1.0, (v - lo) / (hi - lo));
        }
        [[nodiscard]] double fromNorm (const dsp::ParamSpec& sp, double n) noexcept
        {
            n = juce::jlimit (0.0, 1.0, n);
            if (sp.logarithmic && sp.min > 0.0f)
                return sp.min * std::pow (static_cast<double> (sp.max) / sp.min, n);
            return sp.min + n * (sp.max - sp.min);
        }

        [[nodiscard]] juce::Point<float> polarPoint (float cx, float cy, float radius, float degFromTop) noexcept
        {
            const float rad = degFromTop * kPi / 180.0f;
            return { cx + radius * std::sin (rad), cy - radius * std::cos (rad) };
        }

        [[nodiscard]] bool wouldCreateSidechainCycle (const model::Project& proj, int effectChannel, int candidateKeyChannel) noexcept
        {
            if (candidateKeyChannel <= 0 || candidateKeyChannel == effectChannel)
                return true;
            if (candidateKeyChannel >= static_cast<int> (proj.mixer.size()))
                return true;
            // Walk downstream from effectChannel through mixer output routes: if effectChannel feeds candidateKeyChannel,
            // keying effectChannel from candidateKeyChannel would create a feedback cycle.
            int cur = effectChannel;
            for (int hop = 0; hop < 32 && cur > 0 && cur < static_cast<int> (proj.mixer.size()); ++hop)
            {
                const int nextOut = proj.mixer[static_cast<size_t> (cur)].output;
                if (nextOut == candidateKeyChannel)
                    return true;
                if (nextOut <= 0 || nextOut == cur)
                    break;
                cur = nextOut;
            }
            return false;
        }

        /** Scrollable, token-styled rendering of the built-in guide (used both in owner-contained overlay and createHelpContent). */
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
                        addBlock (juce::String::fromUTF8 (s.hint.c_str()), font (11.0f), colour::accent, 14.0f);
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
                const int w = std::max (200, viewport.getMaximumVisibleWidth());
                page.setSize (w, page.layoutFor (w));
            }
            void lookAndFeelChanged() override
            {
                resized();
                repaint();
            }

            HelpPage page;
            juce::Viewport viewport;
        };
    }

    // =========================================================================================
    // Owner-contained Controls Drawer covering ALL 80 parameters (never spawns a top-level window)
    struct MrSootherView::ControlsOverlay final : public juce::Component, private juce::Timer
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

        ControlsOverlay (MrSootherView& o) : owner (o)
        {
            setOpaque (false);
            setWantsKeyboardFocus (true);

            titleLabel.setText ("All controls " + dotChar() + " 80", juce::dontSendNotification);
            titleLabel.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (titleLabel);

            defaultsBtn.setButtonText ("Defaults");
            defaultsBtn.setTooltip ("Reset all 80 parameters to native defaults");
            defaultsBtn.onClick = [this] { owner.initDefaults(); sync(); };
            addAndMakeVisible (defaultsBtn);

            closeBtn.setButtonText ("Close");
            closeBtn.setTooltip ("Close Controls drawer (Escape)");
            closeBtn.onClick = [this] { owner.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            for (int i = 0; i < sd::paramCount; ++i)
            {
                auto row = std::make_unique<Row>();
                row->index = i;
                buildRow (*row);
                content.addAndMakeVisible (row->label);
                if (row->isChoice) content.addAndMakeVisible (row->combo);
                else if (row->isToggle) content.addAndMakeVisible (row->toggle);
                else content.addAndMakeVisible (row->slider);
                rows.push_back (std::move (row));
            }

            viewport.setViewedComponent (&content, false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
            applyTheme();
            sync();
        }

        ~ControlsOverlay() override
        {
            stopTimer();
            viewport.setViewedComponent (nullptr, false);
        }

        void openChanged (bool open)
        {
            setVisible (open);
            if (open)
            {
                applyTheme();
                sync();
                startTimerHz (10);
                toFront (true);
            }
            else
            {
                stopTimer();
            }
        }

        void applyTheme()
        {
            titleLabel.setFont (font (14.0f, Weight::semibold));
            titleLabel.setColour (juce::Label::textColourId, colour::text);
            for (auto& r : rows)
            {
                r->label.setFont (font (12.0f, Weight::semibold));
                r->label.setColour (juce::Label::textColourId, colour::text);
            }
            repaint();
        }

        void buildRow (Row& r)
        {
            const auto* sp = specAt (r.index);
            if (sp == nullptr)
                return;
            const juce::String nm = juce::String::fromUTF8 (sp->name);
            r.label.setText (nm, juce::dontSendNotification);
            r.label.setJustificationType (juce::Justification::centredLeft);
            Row* rp = &r;
            if (dsp::choiceCount (*sp) > 0)
            {
                r.isChoice = true;
                for (int i = 0; i < dsp::choiceCount (*sp); ++i)
                    r.combo.addItem (juce::String::fromUTF8 (dsp::choiceName (*sp, static_cast<float> (i)).c_str()), i + 1);
                r.combo.setTitle (nm);
                r.combo.onChange = [this, rp]
                {
                    if (syncing) return;
                    owner.beginGesture (rp->index, true);
                    owner.setParam (rp->index, static_cast<float> (rp->combo.getSelectedId() - 1), false);
                    owner.beginGesture (rp->index, false);
                };
            }
            else if (sp->toggle)
            {
                r.isToggle = true;
                r.toggle.setButtonText (nm);
                r.toggle.setTitle (nm);
                r.toggle.onClick = [this, rp]
                {
                    if (syncing) return;
                    owner.beginGesture (rp->index, true);
                    owner.setParam (rp->index, rp->toggle.getToggleState() ? 1.0f : 0.0f, false);
                    owner.beginGesture (rp->index, false);
                };
            }
            else
            {
                r.slider.setSliderStyle (juce::Slider::LinearHorizontal);
                r.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 84, 22);
                r.slider.setRange (static_cast<double> (sp->min), static_cast<double> (sp->max), 0.0);
                if (sp->logarithmic && sp->min > 0.0f)
                    r.slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (sp->min) * sp->max));
                const int idx = r.index;
                r.slider.textFromValueFunction = [this, idx] (double v)
                {
                    return owner.formatParamValue (idx, static_cast<float> (v));
                };
                r.slider.valueFromTextFunction = [idx] (const juce::String& text)
                {
                    double out = 0.0;
                    if (parseNumericInput (text, idx, out))
                        return out;
                    if (const auto* s = specAt (idx); s != nullptr)
                        return static_cast<double> (s->defaultValue);
                    return 0.0;
                };
                r.slider.setTitle (nm);
                r.slider.setDoubleClickReturnValue (true, static_cast<double> (sp->defaultValue));
                r.slider.updateText();
                r.slider.onDragStart = [this, rp] { dragging = true; owner.beginGesture (rp->index, true); };
                r.slider.onDragEnd = [this, rp] { owner.beginGesture (rp->index, false); dragging = false; };
                r.slider.onValueChange = [this, rp]
                {
                    if (syncing) return;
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
                if (r->isChoice)
                    r->combo.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
                else if (r->isToggle)
                    r->toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
                else if (! r->slider.isMouseButtonDown())
                    r->slider.setValue (static_cast<double> (v), juce::dontSendNotification);
            }
            syncing = false;
        }

        void timerCallback() override
        {
            if (isVisible())
                sync();
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::canvas.withAlpha (0.72f));
            g.fillRect (getLocalBounds());

            const auto card = cardBounds().toFloat();
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, 10.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card.reduced (0.5f), 10.0f, 1.2f);
            g.setColour (hairLine());
            g.drawLine (card.getX() + 12.0f, card.getY() + 44.0f, card.getRight() - 12.0f, card.getY() + 44.0f, 1.0f);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! cardBounds().contains (e.getPosition()))
                owner.setControlsDrawerOpen (false);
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

        juce::Rectangle<int> cardBounds() const noexcept
        {
            return getLocalBounds().reduced (std::max (14, getWidth() / 14), std::max (12, getHeight() / 14));
        }

        void resized() override
        {
            auto card = cardBounds();
            auto top = card.removeFromTop (44).reduced (14, 8);
            closeBtn.setBounds (top.removeFromRight (72));
            top.removeFromRight (8);
            defaultsBtn.setBounds (top.removeFromRight (82));
            titleLabel.setBounds (top);

            viewport.setBounds (card.reduced (12, 8));
            const int rowH = 30;
            const int w = std::max (240, viewport.getMaximumVisibleWidth());
            int y = 4;
            for (auto& r : rows)
            {
                if (r->index == sd::globalParamCount)
                    y += 10;
                const int labelW = std::min (180, w / 3);
                r->label.setBounds (0, y, labelW, rowH - 4);
                const juce::Rectangle<int> ctrl (labelW + 8, y, std::max (100, w - labelW - 14), rowH - 4);
                r->combo.setBounds (ctrl);
                r->toggle.setBounds (ctrl);
                r->slider.setBounds (ctrl);
                y += rowH;
            }
            content.setSize (w, y + 8);
        }

        MrSootherView& owner;
        juce::Label titleLabel;
        juce::TextButton defaultsBtn, closeBtn;
        juce::Viewport viewport;
        juce::Component content;
        std::vector<std::unique_ptr<Row>> rows;
        bool syncing = false, dragging = false;
    };

    // =========================================================================================
    // Owner-contained Help Guide Overlay (never spawns a top-level window)
    struct MrSootherView::HelpOverlay final : public juce::Component
    {
        HelpOverlay (MrSootherView& o, const model::guides::Guide& guide) : owner (o), inner (guide)
        {
            setOpaque (false);
            setWantsKeyboardFocus (true);
            titleLabel.setText ("Mr. Soother " + dotChar() + " Quick guide & walkthroughs", juce::dontSendNotification);
            titleLabel.setJustificationType (juce::Justification::centredLeft);
            addAndMakeVisible (titleLabel);

            closeBtn.setButtonText ("Close");
            closeBtn.onClick = [this] { owner.setHelpOpen (false); };
            addAndMakeVisible (closeBtn);
            addAndMakeVisible (inner);
            applyTheme();
        }

        void applyTheme()
        {
            titleLabel.setFont (font (14.0f, Weight::semibold));
            titleLabel.setColour (juce::Label::textColourId, colour::text);
            inner.lookAndFeelChanged();
            repaint();
        }

        juce::Rectangle<int> cardBounds() const noexcept
        {
            return getLocalBounds().reduced (std::max (16, getWidth() / 12), std::max (12, getHeight() / 12));
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::canvas.withAlpha (0.72f));
            g.fillRect (getLocalBounds());
            const auto card = cardBounds().toFloat();
            g.setColour (colour::panel);
            g.fillRoundedRectangle (card, 10.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card.reduced (0.5f), 10.0f, 1.2f);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! cardBounds().contains (e.getPosition()))
                owner.setHelpOpen (false);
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

        void resized() override
        {
            auto card = cardBounds();
            auto top = card.removeFromTop (42).reduced (14, 7);
            closeBtn.setBounds (top.removeFromRight (72));
            titleLabel.setBounds (top);
            inner.setBounds (card.reduced (4, 4));
        }

        MrSootherView& owner;
        juce::Label titleLabel;
        juce::TextButton closeBtn;
        HelpContent inner;
    };

    // =========================================================================================
    // Owner-contained Save / Rename User Preset prompt (never spawns a modal popup window)
    struct MrSootherView::SavePromptOverlay final : public juce::Component
    {
        SavePromptOverlay (MrSootherView& o, bool renameMode, const juce::String& initialName, const juce::String& oldNameToReplace)
            : owner (o), isRename (renameMode), oldName (oldNameToReplace)
        {
            setOpaque (false);
            setWantsKeyboardFocus (true);
            titleLabel.setText (isRename ? "Rename user preset" : "Save user preset", juce::dontSendNotification);
            titleLabel.setFont (font (14.5f, Weight::semibold));
            titleLabel.setColour (juce::Label::textColourId, colour::text);
            addAndMakeVisible (titleLabel);

            hintLabel.setText ("Saves all 80 Mr. Soother parameters to your user library.", juce::dontSendNotification);
            hintLabel.setFont (font (11.5f));
            hintLabel.setColour (juce::Label::textColourId, colour::textDim);
            addAndMakeVisible (hintLabel);

            nameBox.setText (initialName, false);
            nameBox.setFont (font (13.0f));
            nameBox.setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            nameBox.setColour (juce::TextEditor::textColourId, colour::text);
            nameBox.setColour (juce::TextEditor::outlineColourId, colour::lineStrong);
            nameBox.setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            nameBox.onReturnKey = [this] { commit(); };
            nameBox.onEscapeKey = [this] { owner.closeSavePrompt(); };
            addAndMakeVisible (nameBox);

            okBtn.setButtonText (isRename ? "Rename" : "Save");
            okBtn.onClick = [this] { commit(); };
            addAndMakeVisible (okBtn);

            cancelBtn.setButtonText ("Cancel");
            cancelBtn.onClick = [this] { owner.closeSavePrompt(); };
            addAndMakeVisible (cancelBtn);
        }

        void commit()
        {
            const juce::String entered = nameBox.getText().trim();
            if (entered.isEmpty())
            {
                owner.closeSavePrompt();
                return;
            }
            const bool ren = isRename;
            const juce::String prev = oldName;
            owner.saveUserPreset (entered);
            if (ren && prev.isNotEmpty() && prev != entered)
                (void) owner.deleteUserPresetByName (prev);
            owner.closeSavePrompt();
        }

        juce::Rectangle<int> cardBounds() const noexcept
        {
            const int w = std::min (420, std::max (260, getWidth() - 40));
            const int h = 156;
            return getLocalBounds().withSizeKeepingCentre (w, h);
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (colour::canvas.withAlpha (0.72f));
            g.fillRect (getLocalBounds());
            const auto card = cardBounds().toFloat();
            g.setColour (colour::raised);
            g.fillRoundedRectangle (card, 10.0f);
            g.setColour (colour::lineStrong);
            g.drawRoundedRectangle (card.reduced (0.5f), 10.0f, 1.2f);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! cardBounds().contains (e.getPosition()))
                owner.closeSavePrompt();
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                owner.closeSavePrompt();
                return true;
            }
            return false;
        }

        void resized() override
        {
            auto r = cardBounds().reduced (16, 14);
            titleLabel.setBounds (r.removeFromTop (24));
            r.removeFromTop (4);
            hintLabel.setBounds (r.removeFromTop (18));
            r.removeFromTop (10);
            nameBox.setBounds (r.removeFromTop (28));
            r.removeFromTop (12);
            auto row = r.removeFromTop (28);
            okBtn.setBounds (row.removeFromRight (84));
            row.removeFromRight (8);
            cancelBtn.setBounds (row.removeFromRight (84));
        }

        void focusEditor()
        {
            nameBox.grabKeyboardFocus();
            nameBox.selectAll();
        }

        MrSootherView& owner;
        bool isRename = false;
        juce::String oldName;
        juce::Label titleLabel, hintLabel;
        juce::TextEditor nameBox;
        juce::TextButton okBtn, cancelBtn;
    };

    // =========================================================================================
    struct MrSootherView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrSootherView& o) : owner (o)
        {
            setTooltip ("Drag to resize (50% - 200%). Double-click resets to 100%. Right-click for sizes.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
            setTitle ("Resize");
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            const float sz = std::clamp (std::min (r.getWidth(), r.getHeight()) * 0.62f, 10.0f, 22.0f);
            tabler::draw (g, tabler::Icon::resizeCorner, r.withSizeKeepingCentre (sz, sz),
                          hovering || dragging ? colour::accent : colour::textDim, 1.8f);
        }
        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                owner.showScaleMenu();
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrSootherView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrSootherView::baseHeight);
            const float next = MrSootherView::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            if (owner.onScaleRequested)
                owner.onScaleRequested (next);
        }
        void mouseUp (const juce::MouseEvent&) override { dragging = false; repaint(); }
        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrSootherView::defaultScale);
        }

        MrSootherView& owner;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    // Static pure helpers
    float MrSootherView::loadDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        const double saved = props.getDoubleValue (setup::key::mrSootherDefaultScale, static_cast<double> (defaultScale));
        return (std::isfinite (saved) && saved > 0.0) ? clampScale (static_cast<float> (saved)) : defaultScale;
    }
    void MrSootherView::saveDefaultScale (float scale)
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (setup::key::mrSootherDefaultScale, static_cast<double> (clampScale (scale)));
        props.saveIfNeeded();
    }
    void MrSootherView::resetDefaultScale()
    {
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.removeValue (setup::key::mrSootherDefaultScale);
        props.saveIfNeeded();
    }

    float MrSootherView::freqToPlotX (double hz) noexcept
    {
        const double f = juce::jlimit (20.0, 20000.0, hz);
        return kPlotX + kPlotW * static_cast<float> (std::log10 (f / 20.0) / 3.0);
    }

    double MrSootherView::plotXToFreq (float x) noexcept
    {
        const double n = juce::jlimit (0.0, 1.0, static_cast<double> ((x - kPlotX) / kPlotW));
        return 20.0 * std::pow (1000.0, n);
    }

    float MrSootherView::dbToPlotY (double db, double rangeDbVal) noexcept
    {
        const double r = std::max (1.0, rangeDbVal);
        const double clamped = juce::jlimit (-1.0, 1.0, db / r);
        return kPlotZeroY - kPlotHalfH * static_cast<float> (clamped);
    }

    double MrSootherView::plotYToDb (float y, double rangeDbVal) noexcept
    {
        const double r = std::max (1.0, rangeDbVal);
        return static_cast<double> ((kPlotZeroY - y) / kPlotHalfH) * r;
    }

    juce::String MrSootherView::formatParamValue (int paramIndex, float value)
    {
        const auto* sp = specAt (paramIndex);
        if (sp == nullptr)
            return {};
        if (paramIndex == sd::maxCutDbIndex)
            return value <= 0.0f ? juce::String ("Off") : juce::String (value, 1) + " dB";
        if (dsp::choiceCount (*sp) > 0)
            return juce::String::fromUTF8 (dsp::choiceName (*sp, value).c_str());
        if (sp->toggle)
            return value >= 0.5f ? "On" : "Off";
        const juce::String unit (sp->unit);
        if (unit == "Hz")     return formatHzText (value);
        if (unit == "%")      return juce::String (juce::roundToInt (value)) + "%";
        if (unit == "ms")     return juce::String (value, paramIndex == sd::attackMsIndex ? 1 : 0) + " ms";
        if (unit == "dB")     return formatSignedDb (value, 1);
        if (unit == "oct")    return formatSignedOct (value);
        if (unit == "dB/oct") return juce::String (juce::roundToInt (value)) + " dB/oct";
        return juce::String (value, 2);
    }

    std::unique_ptr<juce::Component> MrSootherView::createHelpContent (int width, int height)
    {
        const auto* guide = guides::find ("mr-soother");
        if (guide == nullptr)
            return nullptr;
        auto content = std::make_unique<HelpContent> (*guide);
        content->setSize (width, height);
        return content;
    }

    // =========================================================================================
    MrSootherView::MrSootherView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        model = sd::create();
        for (size_t i = 0; i < values.size(); ++i)
        {
            const auto* sp = specAt (static_cast<int> (i));
            values[i] = sanitizeParam (static_cast<int> (i), sp != nullptr ? sp->defaultValue : 0.0f);
        }
        smoothIn0.fill (-120.0f); smoothIn1.fill (-120.0f);
        smoothCut0.fill (0.0f);   smoothCut1.fill (0.0f);
        heldIn0.fill (-120.0f);   heldIn1.fill (-120.0f);
        heldCut0.fill (0.0f);     heldCut1.fill (0.0f);

        for (size_t i = 0; i < sensCurveFreq.size(); ++i)
            sensCurveFreq[i] = 20.0 * std::pow (1000.0, static_cast<double> (i) / static_cast<double> (sensCurveFreq.size() - 1));

        {
            const auto env = juce::SystemStats::getEnvironmentVariable ("MS_REDUCED_MOTION", "0").trim().toLowerCase();
            reducedMotion = (env == "1" || env == "true" || env == "yes") || setup::reducedMotionEnabled();
        }
        {
            juce::PropertiesFile props (setup::appSettingsOptions());
            favourites.addTokens (props.getValue (kFavouritesKey, ""), ",", "");
            favourites.removeEmptyStrings();
            defaultPresetId = props.getValue (kDefaultPresetKey, "");
        }

        search = std::make_unique<juce::TextEditor>();
        search->setTextToShowWhenEmpty ("Search name, group or use", colour::textDim);
        search->setTitle ("Search presets");
        search->setFont (font (12.5f));
        search->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
        search->setColour (juce::TextEditor::textColourId, colour::text);
        search->setColour (juce::TextEditor::outlineColourId, colour::lineStrong);
        search->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
        search->onTextChange = [this] { searchText = search->getText().trim().toLowerCase(); presetScroll = 0; buildLayout(); repaint(); };
        search->onEscapeKey = [this] { search->clear(); searchText.clear(); setPresetStudioOpen (false); grabKeyboardFocus(); };
        addChildComponent (*search);

        controlsOverlay = std::make_unique<ControlsOverlay> (*this);
        addChildComponent (*controlsOverlay);

        if (const auto* guide = guides::find ("mr-soother"))
        {
            helpOverlay = std::make_unique<HelpOverlay> (*this, *guide);
            addChildComponent (*helpOverlay);
        }

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrSootherView::~MrSootherView()
    {
        stopTimer();
        endActiveDrag (false);
        studio.removeListener (this);
        if (auto* fx = liveEffect())
            sd::setAuditionMode (*fx, sd::AuditionMode::normal);
    }

    // =========================================================================================
    model::Effect* MrSootherView::effect() { return studio.project().findEffect (effectId); }
    const model::Effect* MrSootherView::effectConst() const { return studio.project().findEffect (effectId); }

    int MrSootherView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    dsp::Effect* MrSootherView::liveEffect() const
    {
        return const_cast<dsp::Effect*> (studio.player().builtInEffect (effectId));
    }

    float MrSootherView::param (int index) const noexcept
    {
        return index >= 0 && static_cast<size_t> (index) < values.size() ? values[static_cast<size_t> (index)] : 0.0f;
    }

    float MrSootherView::bandValue (int band, int offset) const noexcept
    {
        if (band < 0 || band >= sd::bandCount || offset < 0 || offset >= sd::paramsPerBand)
            return 0.0f;
        return param (sd::bandParam (band, offset));
    }

    void MrSootherView::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void MrSootherView::setParam (int index, float value, bool checkpoint)
    {
        setParams ({ { index, value } }, checkpoint);
    }

    void MrSootherView::setParams (const std::vector<std::pair<int, float>>& changes, bool checkpoint)
    {
        std::vector<std::pair<std::string, float>> ids;
        ids.reserve (changes.size());
        for (const auto& [index, rawVal] : changes)
        {
            const auto* sp = specAt (index);
            if (sp == nullptr)
                continue;
            float v = sanitizeParam (index, rawVal);
            if (index == sd::lowHzIndex)
                v = std::min (v, std::max (20.0f, param (sd::highHzIndex) / 1.1f));
            else if (index == sd::highHzIndex)
                v = std::max (v, std::min (20000.0f, param (sd::lowHzIndex) * 1.1f));
            values[static_cast<size_t> (index)] = v;
            ids.push_back ({ std::string (std::string_view (sp->id)), v });
        }
        curveDirty = true;
        edit ([ids] (model::Effect& e) { for (const auto& [k, v] : ids) e.params[k] = v; }, checkpoint);
    }

    void MrSootherView::setChoice (int index, float value)
    {
        if (std::fabs (param (index) - value) < 1.0e-6f)
            return;
        beginGesture (index, true);
        setParam (index, value, false);
        beginGesture (index, false);
    }

    void MrSootherView::beginGesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        if (begin)
            studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    void MrSootherView::gesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp != nullptr)
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    void MrSootherView::endActiveDrag (bool cancel)
    {
        if (drag == Drag::none)
            return;
        if (cancel)
        {
            if (drag == Drag::control && dragParam >= 0)
                setParam (dragParam, dragStartVal, false);
            else if (drag == Drag::windowLow)
                setParam (sd::lowHzIndex, dragStartVal, false);
            else if (drag == Drag::windowHigh)
                setParam (sd::highHzIndex, dragStartVal, false);
            else if (drag == Drag::node && dragBand >= 0)
                setParams ({ { sd::bandParam (dragBand, sd::bFreq), dragStartBandFreq },
                             { sd::bandParam (dragBand, sd::bSens), dragStartBandSens } }, false);
        }
        if (dragGesture)
        {
            if (drag == Drag::control && dragParam >= 0)
                gesture (dragParam, false);
            else if (drag == Drag::windowLow)
                gesture (sd::lowHzIndex, false);
            else if (drag == Drag::windowHigh)
                gesture (sd::highHzIndex, false);
            else if (drag == Drag::node && dragBand >= 0)
            {
                gesture (sd::bandParam (dragBand, sd::bFreq), false);
                gesture (sd::bandParam (dragBand, sd::bSens), false);
            }
        }
        dragGesture = false;
        drag = Drag::none;
        dragHit = -1;
        dragBand = -1;
        dragParam = -1;
        pressedHit = -1;
    }

    void MrSootherView::storeUiState()
    {
        const std::string blob = sd::encodeState (uiSt);
        lastBlob = blob;
        edit ([blob] (model::Effect& e) { e.pluginState = model::SharedBlob (blob); }, false);
    }

    void MrSootherView::setAudition (sd::AuditionMode m)
    {
        if (bypassed && m != sd::AuditionMode::normal)
            m = sd::AuditionMode::normal;
        if (m == sd::AuditionMode::keyListen && (param (sd::keyModeIndex) < 0.5f || keyStatusNow() == sd::KeyStatus::missing))
            m = sd::AuditionMode::normal;
        if (m == sd::AuditionMode::bandListen && (selBand < 0 || ! bandOnNow (selBand)))
            m = sd::AuditionMode::normal;
        audition = m;
        if (auto* fx = liveEffect())
        {
            sd::setAuditionMode (*fx, m);
            if (m == sd::AuditionMode::bandListen && selBand >= 0)
                sd::setListenBand (*fx, selBand);
        }
        relayout();
    }

    void MrSootherView::setAuditionModeForUi (sd::AuditionMode m) { setAudition (m); }
    void MrSootherView::setReducedMotion (bool reduced) { reducedMotion = reduced; repaint(); }

    void MrSootherView::setPreviewTelemetry (bool on)
    {
        previewActive = on;
        liveAudio = on;
        curveDirty = true;
        syncModel();
        repaint();
    }

    void MrSootherView::setPreviewKeyStatus (sd::KeyStatus status)
    {
        previewKey = status;
        previewKeyForced = true;
        syncModel();
        relayout();
    }

    void MrSootherView::injectTelemetryForTest (const sd::Telemetry& snapshot, bool live)
    {
        testTelInjected = true;
        previewActive = false;
        liveAudio = live;
        tel = snapshot;
        for (size_t i = 0; i < static_cast<size_t> (kPts); ++i)
        {
            smoothIn0[i] = snapshot.inputSpectrumDb0[i];
            smoothIn1[i] = snapshot.inputSpectrumDb1[i];
            smoothCut0[i] = snapshot.cutDb0[i];
            smoothCut1[i] = snapshot.cutDb1[i];
        }
        vuL = snapshot.vuDbL;
        vuR = snapshot.vuDbR;
        if (holdActive)
        {
            // Hold preserves its frozen snapshot even when new telemetry arrives.
        }
        relayout();
    }

    void MrSootherView::clearTelemetryOverrideForTest()
    {
        testTelInjected = false;
        relayout();
    }

    void MrSootherView::selectBand (int band)
    {
        // Keep persistent inspector bound to 0..7; if -1 is passed, fall back to first active band or 0.
        if (band >= 0 && band < sd::bandCount)
            selBand = band;
        else
        {
            int firstActive = 0;
            for (int b = 0; b < sd::bandCount; ++b)
                if (bandOnNow (b)) { firstActive = b; break; }
            selBand = firstActive;
        }
        uiSt.selectedBand = selBand;
        curveDirty = true;
        syncModel();
        if (audition == sd::AuditionMode::bandListen)
        {
            if (bandOnNow (selBand))
            {
                if (auto* fx = liveEffect())
                    sd::setListenBand (*fx, selBand);
            }
            else
            {
                setAudition (sd::AuditionMode::normal);
            }
        }
        relayout();
    }

    void MrSootherView::setPresetStudioOpen (bool open)
    {
        uiSt.presetDrawerOpen = open;
        if (open)
        {
            tiltOpen = false;
            setControlsDrawerOpen (false);
            setHelpOpen (false);
        }
        if (search != nullptr)
        {
            search->setVisible (open);
            if (open)
                search->toFront (true);
        }
        storeUiState();
        relayout();
    }

    void MrSootherView::setMonitorView (bool monitor)
    {
        uiSt.viewMode = monitor ? 1 : 0;
        storeUiState();
        relayout();
    }

    void MrSootherView::setTiltDrawerOpen (bool open)
    {
        tiltOpen = open;
        if (open)
        {
            if (uiSt.presetDrawerOpen)
                setPresetStudioOpen (false);
            setControlsDrawerOpen (false);
            setHelpOpen (false);
        }
        relayout();
    }

    void MrSootherView::setControlsDrawerOpen (bool open)
    {
        if (controlsOverlay == nullptr)
            return;
        if (open)
        {
            tiltOpen = false;
            if (uiSt.presetDrawerOpen)
                setPresetStudioOpen (false);
            setHelpOpen (false);
            layoutChildOverlays();
        }
        controlsOverlay->openChanged (open);
        repaint();
    }

    bool MrSootherView::isControlsDrawerOpen() const noexcept
    {
        return controlsOverlay != nullptr && controlsOverlay->isVisible();
    }

    void MrSootherView::setHelpOpen (bool open)
    {
        if (helpOverlay == nullptr)
            return;
        if (open)
        {
            tiltOpen = false;
            if (uiSt.presetDrawerOpen)
                setPresetStudioOpen (false);
            setControlsDrawerOpen (false);
            layoutChildOverlays();
            helpOverlay->applyTheme();
            helpOverlay->setVisible (true);
            helpOverlay->toFront (true);
        }
        else
        {
            helpOverlay->setVisible (false);
        }
        repaint();
    }

    bool MrSootherView::isHelpOpen() const noexcept
    {
        return helpOverlay != nullptr && helpOverlay->isVisible();
    }

    void MrSootherView::setHold (bool held)
    {
        if (held == holdActive)
            return;
        holdActive = held;
        if (holdActive)
        {
            heldTel = tel;
            heldIn0 = smoothIn0;
            heldIn1 = smoothIn1;
            heldCut0 = smoothCut0;
            heldCut1 = smoothCut1;
            heldVuL = vuL;
            heldVuR = vuR;
        }
        relayout();
    }

    void MrSootherView::setShowInput (bool show)
    {
        showInput = show;
        relayout();
    }

    void MrSootherView::setPlotRangeDb (int r)
    {
        if (std::find (kRanges.begin(), kRanges.end(), r) == kRanges.end())
            return;
        uiSt.plotRangeDb = r;
        storeUiState();
        relayout();
    }

    void MrSootherView::setQualityLock (bool locked)
    {
        uiSt.qualityLock = locked;
        storeUiState();
        relayout();
    }

    void MrSootherView::setLowLatencyLock (bool locked)
    {
        uiSt.lowLatencyLock = locked;
        storeUiState();
        relayout();
    }

    void MrSootherView::setPresetDisplayOverrideForTest (const juce::String& labelOverride)
    {
        presetLabelOverride = labelOverride;
        relayout();
    }

    void MrSootherView::relayout()
    {
        buildLayout();
        layoutChildOverlays();
        repaint();
    }

    void MrSootherView::projectChanged() { refresh(); }

    void MrSootherView::libraryChanged()
    {
        presetsLoaded = false;
        if (const auto* e = effect())
        {
            reloadPresets();
            updatePresetLabel (captureParams (*e));
            relayout();
        }
    }

    void MrSootherView::lookAndFeelChanged()
    {
        if (search != nullptr)
        {
            search->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
            search->setColour (juce::TextEditor::textColourId, colour::text);
            search->setColour (juce::TextEditor::outlineColourId, colour::lineStrong);
            search->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            search->setTextToShowWhenEmpty ("Search name, group or use", colour::textDim);
        }
        if (controlsOverlay != nullptr)
            controlsOverlay->applyTheme();
        if (helpOverlay != nullptr)
            helpOverlay->applyTheme();
        relayout();
    }

    void MrSootherView::refresh()
    {
        const auto* e = effect();
        if (e == nullptr)
        {
            juce::MessageManager::callAsync ([id = effectId] { EffectEditor::close (id); });
            return;
        }
        const auto live = captureParams (*e);
        int idx = 0;
        for (const auto& sp : sd::specs())
        {
            values[static_cast<size_t> (idx)] = live.at (sp.id);
            ++idx;
        }
        bypassed = e->bypassed;
        if (bypassed && audition != sd::AuditionMode::normal)
            setAudition (sd::AuditionMode::normal);

        const std::string blob = e->pluginState.str();
        if (blob != lastBlob)
        {
            lastBlob = blob;
            sd::UiState st;
            if (sd::decodeState (blob, st))
                uiSt = st;
            else
                uiSt = sd::UiState {};
            selBand = (uiSt.selectedBand >= 0 && uiSt.selectedBand < sd::bandCount) ? uiSt.selectedBand : 0;
            if (search != nullptr)
                search->setVisible (uiSt.presetDrawerOpen);
        }
        curveDirty = true;
        captureActiveSlot();
        if (! presetsLoaded)
            reloadPresets();
        updatePresetLabel (live);
        syncModel();
        buildLayout();
        layoutChildOverlays();
        repaint();
    }

    // =========================================================================================
    // Presets
    void MrSootherView::reloadPresets()
    {
        presetEntries.clear();
        const auto& specs = sd::specs();
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrSoother))
        {
            PresetEntry pe;
            pe.id = juce::String::fromUTF8 (p.id.c_str());
            pe.name = juce::String::fromUTF8 (p.name.c_str());
            pe.group = juce::String::fromUTF8 (p.group.c_str());
            pe.description = juce::String::fromUTF8 (p.description.c_str());
            pe.readOnly = true;
            const auto vals = dsp::valuesFor (dsp::EffectType::mrSoother, p);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                pe.params[specs[i].id] = sanitizeParam (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (pe));
        }
        for (const auto& u : effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrSoother))
        {
            if (u.type != dsp::EffectType::mrSoother)
                continue;
            PresetEntry pe;
            pe.id = "user:" + u.name;
            pe.name = u.name;
            pe.group = "Yours";
            pe.description = u.description;
            pe.readOnly = false;
            const auto vals = effectPresets::valuesFor (u);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                pe.params[specs[i].id] = sanitizeParam (static_cast<int> (i), vals[i]);
            presetEntries.push_back (std::move (pe));
        }
        presetsLoaded = true;
    }

    void MrSootherView::applyPreset (int idx, bool asPreview)
    {
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;
        const bool wasPreviewing = asPreview && previewing;
        if (asPreview && ! previewing)
        {
            previewSnapshot = captureParams (*effect());
            previewing = true;
        }
        const auto chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        selectedPresetRow = idx;
        lastLoadedPresetName = chosen.name;
        const bool keepQuality = uiSt.qualityLock;
        const bool keepLatency = uiSt.lowLatencyLock;
        edit ([params = chosen.params, keepQuality, keepLatency] (model::Effect& fx)
        {
            for (const auto& sp : sd::specs())
            {
                const std::string pid (sp.id);
                if (keepQuality && (pid == "quality" || pid == "phase"))
                    continue;
                if (keepLatency && pid == "lowLatency")
                    continue;
                const auto it = params.find (pid);
                fx.params[pid] = it != params.end() ? it->second : sp.defaultValue;
            }
        }, ! wasPreviewing);
        setAudition (sd::AuditionMode::normal);
        setHold (false);
        int firstOn = 0;
        for (int b = 0; b < sd::bandCount; ++b)
            if (bandOnNow (b)) { firstOn = b; break; }
        selBand = firstOn;
        uiSt.selectedBand = selBand;
        studio.setMessage ("Mr. Soother preset: " + chosen.name);
        relayout();
    }

    void MrSootherView::commitPreview()
    {
        previewing = false;
        previewSnapshot.clear();
        relayout();
    }

    void MrSootherView::cancelPreview()
    {
        if (! previewing)
            return;
        const auto snap = previewSnapshot;
        previewing = false;
        previewSnapshot.clear();
        edit ([snap] (model::Effect& fx)
        {
            for (const auto& [k, v] : snap)
                fx.params[k] = v;
        }, false);
        setAudition (sd::AuditionMode::normal);
        studio.setMessage ("Mr. Soother: preview cancelled, previous settings restored.");
    }

    void MrSootherView::stepPreset (int delta)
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
        const int next = anchorIdx >= 0 ? (anchorIdx + delta + count) % count : (delta > 0 ? 0 : count - 1);
        applyPreset (next, false);
    }

    void MrSootherView::restorePreset()
    {
        reloadPresets();
        int idx = selectedPresetRow >= 0 && static_cast<size_t> (selectedPresetRow) < presetEntries.size()
                    ? selectedPresetRow
                    : activePresetIndex;
        if (idx < 0 && lastLoadedPresetName.isNotEmpty())
        {
            for (size_t i = 0; i < presetEntries.size(); ++i)
                if (presetEntries[i].name == lastLoadedPresetName)
                    idx = static_cast<int> (i);
        }
        if (idx >= 0)
            applyPreset (idx, false);
        else
            initDefaults();
    }

    void MrSootherView::initDefaults()
    {
        if (effect() == nullptr)
            return;
        const bool keepQuality = uiSt.qualityLock;
        const bool keepLatency = uiSt.lowLatencyLock;
        edit ([keepQuality, keepLatency] (model::Effect& fx)
        {
            for (const auto& sp : sd::specs())
            {
                const std::string pid (sp.id);
                if (keepQuality && (pid == "quality" || pid == "phase"))
                    continue;
                if (keepLatency && pid == "lowLatency")
                    continue;
                fx.params[pid] = sp.defaultValue;
            }
        }, true);
        setAudition (sd::AuditionMode::normal);
        setHold (false);
        selectBand (0);
        studio.setMessage ("Mr. Soother: initialized to native defaults.");
    }

    void MrSootherView::openSavePrompt (bool rename)
    {
        if (effect() == nullptr)
            return;
        juce::String startName;
        juce::String oldName;
        if (rename)
        {
            const int row = selectedPresetRow >= 0 ? selectedPresetRow : activePresetIndex;
            if (row < 0 || static_cast<size_t> (row) >= presetEntries.size() || presetEntries[static_cast<size_t> (row)].readOnly)
            {
                studio.setMessage ("Mr. Soother: factory presets are read-only. Select one of your own presets to rename.");
                return;
            }
            oldName = presetEntries[static_cast<size_t> (row)].name;
            startName = oldName;
        }
        else
        {
            startName = lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " Custom") : juce::String ("My Soother");
        }
        savePrompt = std::make_unique<SavePromptOverlay> (*this, rename, startName, oldName);
        addAndMakeVisible (*savePrompt);
        layoutChildOverlays();
        savePrompt->toFront (true);
        savePrompt->focusEditor();
    }

    void MrSootherView::closeSavePrompt()
    {
        savePrompt.reset();
        grabKeyboardFocus();
        repaint();
    }

    void MrSootherView::saveUserPreset (const juce::String& rawName)
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const juce::String name = rawName.trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf ("/\\:*?\"<>|") || name.contains (".."))
        {
            studio.setMessage ("Mr. Soother: use a preset name of 1 to 64 characters without / \\ : * ? \" < > | or ..");
            return;
        }
        const auto live = captureParams (*e);
        effectPresets::UserPreset p;
        p.type = dsp::EffectType::mrSoother;
        p.name = name;
        for (const auto& sp : sd::specs())
        {
            const auto it = live.find (sp.id);
            p.params[sp.id] = it != live.end() ? it->second : sp.defaultValue;
        }
        const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrSoother);
        const auto saved = effectPresets::save (folder, p);
        if (saved.failed())
        {
            studio.setMessage (saved.getErrorMessage());
            return;
        }
        lastLoadedPresetName = name;
        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr. Soother: saved user preset " + name + ".");
    }

    bool MrSootherView::deleteUserPresetByName (const juce::String& name)
    {
        const auto f = effectPresets::fileFor (effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrSoother), name);
        if (! f.existsAsFile())
            return false;
        const bool ok = f.deleteFile();
        if (ok)
        {
            selectedPresetRow = -1;
            reloadPresets();
            studio.saveBrowserLibrary();
            refresh();
        }
        return ok;
    }

    void MrSootherView::deleteSelectedUserPreset()
    {
        const int row = (selectedPresetRow >= 0 && static_cast<size_t> (selectedPresetRow) < presetEntries.size())
                        ? selectedPresetRow
                        : activePresetIndex;
        if (row < 0 || static_cast<size_t> (row) >= presetEntries.size())
            return;
        const auto& pe = presetEntries[static_cast<size_t> (row)];
        if (pe.readOnly)
        {
            studio.setMessage ("Mr. Soother: factory presets are read-only and cannot be deleted.");
            return;
        }
        const juce::String name = pe.name;
        if (deleteUserPresetByName (name))
            studio.setMessage ("Mr. Soother: deleted user preset " + name + ".");
    }

    void MrSootherView::setDefaultPreset()
    {
        const int idx = selectedPresetRow >= 0 ? selectedPresetRow : activePresetIndex;
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size())
            return;
        defaultPresetId = presetEntries[static_cast<size_t> (idx)].id;
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (kDefaultPresetKey, defaultPresetId);
        props.saveIfNeeded();
        studio.setMessage ("Mr. Soother: " + presetEntries[static_cast<size_t> (idx)].name + " set as default.");
        relayout();
    }

    bool MrSootherView::isFavourite (const juce::String& id) const { return favourites.contains (id); }

    void MrSootherView::toggleFavourite (const juce::String& id)
    {
        if (favourites.contains (id))
            favourites.removeString (id);
        else
            favourites.add (id);
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (kFavouritesKey, favourites.joinIntoString (","));
        props.saveIfNeeded();
        relayout();
    }

    juce::StringArray MrSootherView::categories() const
    {
        juce::StringArray c { "All", "Favourites", "Yours" };
        for (const auto& p : presetEntries)
            if (p.readOnly && ! c.contains (p.group))
                c.add (p.group);
        return c;
    }

    std::vector<int> MrSootherView::visiblePresets() const
    {
        std::vector<int> out;
        const auto cats = categories();
        const juce::String cat = categoryIndex >= 0 && categoryIndex < cats.size() ? cats[categoryIndex] : juce::String ("All");
        for (size_t i = 0; i < presetEntries.size(); ++i)
        {
            const auto& p = presetEntries[i];
            if (cat == "Favourites" && ! isFavourite (p.id)) continue;
            if (cat == "Yours" && p.readOnly) continue;
            if (cat != "All" && cat != "Favourites" && cat != "Yours" && p.group != cat) continue;
            if (searchText.isNotEmpty())
            {
                const auto hay = (p.name + " " + p.group + " " + p.description + " " + p.id).toLowerCase();
                if (! hay.contains (searchText))
                    continue;
            }
            out.push_back (static_cast<int> (i));
        }
        return out;
    }

    bool MrSootherView::activePresetIsUser() const noexcept
    {
        return activePresetIndex >= 0
            && static_cast<size_t> (activePresetIndex) < presetEntries.size()
            && ! presetEntries[static_cast<size_t> (activePresetIndex)].readOnly;
    }

    void MrSootherView::updatePresetLabel (const std::map<std::string, float>& live)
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
        }
        else
        {
            activePresetIndex = -1;
            presetLabel = lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " *") : juce::String ("Custom *");
        }
    }

    // =========================================================================================
    // A/B compare, bypass, sidechain routing
    void MrSootherView::captureActiveSlot()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const auto live = captureParams (*e);
        abSlots[static_cast<size_t> (activeAbSlot)] = live;
        if (! abInitialized)
        {
            abSlots[1 - static_cast<size_t> (activeAbSlot)] = live;
            abInitialized = true;
        }
    }

    void MrSootherView::switchAbSlot (int slot)
    {
        slot = juce::jlimit (0, 1, slot);
        if (effect() == nullptr || slot == activeAbSlot)
            return;
        captureActiveSlot();
        activeAbSlot = slot;
        const auto snapshot = abSlots[static_cast<size_t> (slot)];
        edit ([snapshot] (model::Effect& e) { for (const auto& [k, v] : snapshot) e.params[k] = v; }, true);
        setAudition (sd::AuditionMode::normal);
        studio.setMessage (slot == 0 ? "Mr. Soother: compare bank A." : "Mr. Soother: compare bank B.");
    }

    void MrSootherView::copyAbSlot()
    {
        if (effect() == nullptr)
            return;
        captureActiveSlot();
        const size_t src = static_cast<size_t> (activeAbSlot);
        abSlots[1 - src] = abSlots[src];
        studio.setMessage (activeAbSlot == 0 ? "Mr. Soother: copied A to B." : "Mr. Soother: copied B to A.");
        relayout();
    }

    void MrSootherView::togglePower()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const bool nowBypassed = ! e->bypassed;
        edit ([nowBypassed] (model::Effect& fx) { fx.bypassed = nowBypassed; }, true);
        if (nowBypassed)
            setAudition (sd::AuditionMode::normal);
    }

    bool MrSootherView::selectSidechainChannel (int mixerChannel)
    {
        auto* e = effect();
        if (e == nullptr)
            return false;
        if (mixerChannel <= 0)
        {
            edit ([] (model::Effect& fx) { fx.sidechain = -1; }, true);
            return true;
        }
        const int myCh = channel();
        if (wouldCreateSidechainCycle (studio.project(), myCh, mixerChannel))
            return false;
        edit ([mixerChannel] (model::Effect& fx) { fx.sidechain = mixerChannel; }, true);
        return true;
    }

    void MrSootherView::showSidechainMenu()
    {
        const auto* e = effectConst();
        if (e == nullptr)
            return;
        const int myCh = channel();
        const int curSc = e->sidechain;
        juce::PopupMenu menu;
        menu.addItem (1, "None (Choose a key)", true, curSc <= 0);
        const auto& mixer = studio.project().mixer;
        for (int ch = 1; ch < static_cast<int> (mixer.size()); ++ch)
        {
            const bool blocked = wouldCreateSidechainCycle (studio.project(), myCh, ch);
            const juce::String label = "Ch " + juce::String (ch) + " " + juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str());
            menu.addItem (100 + ch, blocked ? (label + " (unavailable)") : label, ! blocked, curSc == ch);
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (map.rect (728.0f, 255.0f, 208.0f, 25.0f))),
                            [safe = juce::Component::SafePointer<MrSootherView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1)
                                    (void) safe->selectSidechainChannel (-1);
                                else if (result >= 100)
                                {
                                    if (safe->selectSidechainChannel (result - 100))
                                        safe->setChoice (sd::keyModeIndex, 1.0f);
                                }
                            });
    }

    void MrSootherView::showScaleMenu()
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1000, "Full Screen");
        menu.addItem (1001, "Set Current Size as Default");
        menu.addItem (1002, "Reset Default Size");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (map.rect (810.0f, 610.0f, 96.0f, 28.0f))),
                            [safe = juce::Component::SafePointer<MrSootherView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1000)
                                    safe->toggleFullScreen();
                                else if (result == 1001)
                                {
                                    MrSootherView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr. Soother: saved default scale " + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "%.");
                                }
                                else if (result == 1002)
                                {
                                    MrSootherView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr. Soother: default scale reset to 100%.");
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrSootherView::toggleFullScreen()
    {
        if (auto* top = getTopLevelComponent())
            if (auto* peer = top->getPeer())
                peer->setFullScreen (! peer->isFullScreen());
    }

    void MrSootherView::showLookMenu()
    {
        juce::PopupMenu menu;
        const auto& allLooks = ui::looks();
        const auto curId = currentLook().id;
        for (size_t i = 0; i < allLooks.size(); ++i)
            menu.addItem (static_cast<int> (i) + 1, allLooks[i].name, true, allLooks[i].id == curId);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (map.rect (394.0f, 610.0f, 168.0f, 28.0f))),
                            [safe = juce::Component::SafePointer<MrSootherView> (this)] (int result)
                            {
                                if (safe == nullptr || result <= 0)
                                    return;
                                const auto& list = ui::looks();
                                const size_t idx = static_cast<size_t> (result - 1);
                                if (idx < list.size())
                                {
                                    applyLook (list[idx].id);
                                    if (auto* top = safe->getTopLevelComponent())
                                        top->sendLookAndFeelChange();
                                    safe->lookAndFeelChanged();
                                }
                            });
    }

    void MrSootherView::showShapeMenu()
    {
        const int b = juce::jlimit (0, sd::bandCount - 1, selBand);
        juce::PopupMenu m;
        const int cur = juce::roundToInt (bandValue (b, sd::bShape));
        for (int i = 0; i < sd::shapeCount; ++i)
            m.addItem (i + 1, kShapeNames[static_cast<size_t> (i)], true, i == cur);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (map.rect (kFieldX[0], 421.0f, kFieldW[0], 30.0f))),
                         [safe = juce::Component::SafePointer<MrSootherView> (this), b] (int r)
                         {
                             if (safe != nullptr && r > 0)
                                 safe->setChoice (sd::bandParam (b, sd::bShape), static_cast<float> (r - 1));
                         });
    }

    void MrSootherView::showRangeMenu()
    {
        juce::PopupMenu m;
        for (const int r : kRanges)
            m.addItem (r, plusMinusChar() + juce::String (r) + " dB", true, r == uiSt.plotRangeDb);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (map.rect (616.0f, 79.0f, 79.0f, 26.0f))),
                         [safe = juce::Component::SafePointer<MrSootherView> (this)] (int r)
                         {
                             if (safe != nullptr && r > 0)
                                 safe->setPlotRangeDb (r);
                         });
    }

    // =========================================================================================
    // Bands & text entry
    bool MrSootherView::shapeUsesSens (int shape) const noexcept
    {
        return shape <= static_cast<int> (sd::Shape::highShelf) || shape == static_cast<int> (sd::Shape::tilt);
    }
    bool MrSootherView::shapeUsesQ (int shape) const noexcept
    {
        return shape == static_cast<int> (sd::Shape::bell)
            || shape == static_cast<int> (sd::Shape::bandPass)
            || shape == static_cast<int> (sd::Shape::bandReject);
    }
    bool MrSootherView::shapeUsesSlope (int shape) const noexcept
    {
        return shape == static_cast<int> (sd::Shape::lowShelf)
            || shape == static_cast<int> (sd::Shape::highShelf)
            || shape == static_cast<int> (sd::Shape::lowCut)
            || shape == static_cast<int> (sd::Shape::highCut)
            || shape == static_cast<int> (sd::Shape::tilt);
    }

    int MrSootherView::firstFreeBand() const noexcept
    {
        for (int b = 0; b < sd::bandCount; ++b)
            if (! bandOnNow (b))
                return b;
        return -1;
    }

    int MrSootherView::bandsInUse() const noexcept
    {
        int n = 0;
        for (int b = 0; b < sd::bandCount; ++b)
            n += bandOnNow (b) ? 1 : 0;
        return n;
    }

    int MrSootherView::addBandAt (double freqHz, double sensDb)
    {
        const int b = firstFreeBand();
        if (b < 0)
        {
            studio.setMessage ("Mr. Soother: all 8 bands are active. Disable or remove one to free a slot.");
            return -1;
        }
        studio.checkpoint();
        std::vector<std::pair<int, float>> ch {
            { sd::bandParam (b, sd::bEnabled), 1.0f },
            { sd::bandParam (b, sd::bShape),   0.0f },
            { sd::bandParam (b, sd::bFreq),    static_cast<float> (juce::jlimit (20.0, 20000.0, freqHz)) },
            { sd::bandParam (b, sd::bSens),    static_cast<float> (juce::jlimit (-12.0, 12.0, sensDb)) },
            { sd::bandParam (b, sd::bQ),       b == 0 ? 1.35f : (b == 1 ? 1.7f : 1.35f) },
            { sd::bandParam (b, sd::bSlope),   12.0f },
            { sd::bandParam (b, sd::bFocus),   0.0f }
        };
        setParams (ch, false);
        uiSt.viewMode = 0;
        selectBand (b);
        studio.setMessage ("Mr. Soother: band " + juce::String (b + 1) + " added (" + juce::String (bandsInUse()) + " / 8).");
        return b;
    }

    void MrSootherView::removeBand (int band)
    {
        if (band < 0 || band >= sd::bandCount)
            return;
        if (! bandOnNow (band))
            return;
        studio.checkpoint();
        setParam (sd::bandParam (band, sd::bEnabled), 0.0f, false);
        if (audition == sd::AuditionMode::bandListen && selBand == band)
            setAudition (sd::AuditionMode::normal);
        // Never renumber automation IDs; keep focus on first remaining active band or same slot.
        int nextSel = band;
        for (int b = 0; b < sd::bandCount; ++b)
            if (bandOnNow (b)) { nextSel = b; break; }
        selectBand (nextSel);
    }

    void MrSootherView::resetBand (int band)
    {
        if (band < 0 || band >= sd::bandCount)
            return;
        studio.checkpoint();
        const float q = band == 0 ? 1.35f : (band == 1 ? 1.7f : 1.0f);
        const float sens = band == 0 ? 5.0f : (band == 1 ? 3.0f : 0.0f);
        setParams ({ { sd::bandParam (band, sd::bShape), 0.0f },
                     { sd::bandParam (band, sd::bSens), sens },
                     { sd::bandParam (band, sd::bQ), q },
                     { sd::bandParam (band, sd::bSlope), 12.0f },
                     { sd::bandParam (band, sd::bFocus), 0.0f } }, false);
    }

    void MrSootherView::nudgeBand (int band, double octaves, double sensDelta)
    {
        if (band < 0 || band >= sd::bandCount)
            return;
        const int shape = juce::roundToInt (bandValue (band, sd::bShape));
        const bool usesSens = shapeUsesSens (shape);
        studio.checkpoint();
        gesture (sd::bandParam (band, sd::bFreq), true);
        if (usesSens && std::fabs (sensDelta) > 0.0)
            gesture (sd::bandParam (band, sd::bSens), true);
        const double f = juce::jlimit (20.0, 20000.0, static_cast<double> (bandValue (band, sd::bFreq)) * std::exp2 (octaves));
        std::vector<std::pair<int, float>> ch { { sd::bandParam (band, sd::bFreq), static_cast<float> (f) } };
        if (usesSens && std::fabs (sensDelta) > 0.0)
        {
            const double s = juce::jlimit (-12.0, 12.0, static_cast<double> (bandValue (band, sd::bSens)) + sensDelta);
            ch.push_back ({ sd::bandParam (band, sd::bSens), static_cast<float> (s) });
        }
        setParams (ch, false);
        gesture (sd::bandParam (band, sd::bFreq), false);
        if (usesSens && std::fabs (sensDelta) > 0.0)
            gesture (sd::bandParam (band, sd::bSens), false);
    }

    bool MrSootherView::commitParamText (int paramIndex, const juce::String& text)
    {
        const auto* sp = specAt (paramIndex);
        if (sp == nullptr)
            return false;
        double v = 0.0;
        if (! parseNumericInput (text, paramIndex, v))
            return false;
        if (paramIndex == sd::maxCutDbIndex && v > 0.0 && v < static_cast<double> (sd::maxCutFloorDb))
            v = static_cast<double> (sd::maxCutFloorDb);
        beginGesture (paramIndex, true);
        setParam (paramIndex, static_cast<float> (v), false);
        beginGesture (paramIndex, false);
        return true;
    }

    void MrSootherView::beginTextEntry (const Hit& h)
    {
        const auto* sp = specAt (h.param);
        if (sp == nullptr)
            return;
        dismissTextEntry (false);
        entry = std::make_unique<juce::TextEditor>();
        entry->setMultiLine (false);
        entry->setReturnKeyStartsNewLine (false);
        entry->setJustification (juce::Justification::centred);
        entry->setFont (monoFont (std::clamp (12.5f * map.s, 9.0f, 20.0f)));
        entry->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
        entry->setColour (juce::TextEditor::textColourId, colour::text);
        entry->setColour (juce::TextEditor::outlineColourId, colour::accent);
        entry->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
        entry->setTitle (juce::String::fromUTF8 (sp->name));
        const float curVal = param (h.param);
        entry->setText (juce::String (curVal, sp->max > 100.0f ? 1 : 2), false);
        entryHit = h;
        const auto box = (h.kind == Kind::dial)
            ? juce::Rectangle<float> (h.r.getCentreX() - 47.0f, 571.0f, 94.0f, 23.0f)
            : h.r;
        entry->setBounds (map.rect (box.getX(), box.getY(), std::max (68.0f, box.getWidth()), std::max (21.0f, box.getHeight())));
        entry->onReturnKey = [this] { dismissTextEntry (true); };
        entry->onEscapeKey = [this] { dismissTextEntry (false); };
        entry->onFocusLost = [this] { dismissTextEntry (true); };
        addAndMakeVisible (*entry);
        entry->toFront (true);
        entry->grabKeyboardFocus();
        entry->selectAll();
    }

    void MrSootherView::dismissTextEntry (bool commit)
    {
        if (entry == nullptr)
            return;
        const juce::String text = entry->getText();
        const int pi = entryHit.param;
        auto old = std::move (entry);
        old->onFocusLost = nullptr;
        old->onReturnKey = nullptr;
        old->onEscapeKey = nullptr;
        removeChildComponent (old.get());
        if (commit && text.isNotEmpty() && pi >= 0)
            (void) commitParamText (pi, text);
        repaint();
    }

    void MrSootherView::clearClip()
    {
        if (auto* fx = liveEffect())
            sd::resetClip (*fx);
        tel.clipL = tel.clipR = false;
        tel.peakDbL = tel.peakDbR = -120.0f;
        heldTel.clipL = heldTel.clipR = false;
        heldTel.peakDbL = heldTel.peakDbR = -120.0f;
        repaint();
    }

    // =========================================================================================
    // Geometry & Layout
    void MrSootherView::updateMap()
    {
        const float w = static_cast<float> (std::max (1, getWidth()));
        const float h = static_cast<float> (std::max (1, getHeight()));
        map.s = std::min (w / static_cast<float> (baseWidth), h / static_cast<float> (baseHeight));
        map.ox = (w - static_cast<float> (baseWidth) * map.s) * 0.5f;
        map.oy = (h - static_cast<float> (baseHeight) * map.s) * 0.5f;
    }

    void MrSootherView::layoutChildOverlays()
    {
        if (resizeHandle != nullptr)
        {
            resizeHandle->setBounds (map.rect (916.0f, 613.0f, 34.0f, 28.0f));
            resizeHandle->toFront (false);
        }
        if (search != nullptr)
        {
            if (uiSt.presetDrawerOpen && ! presetOverlayRect.isEmpty())
            {
                search->setBounds (map.rect (presetOverlayRect.getX() + 14.0f, presetOverlayRect.getY() + 42.0f,
                                             presetOverlayRect.getWidth() - 28.0f, 26.0f));
                search->setVisible (true);
            }
            else
            {
                search->setVisible (false);
            }
        }
        const auto fullBounds = map.rect (0.0f, 0.0f, static_cast<float> (baseWidth), static_cast<float> (baseHeight));
        if (controlsOverlay != nullptr)
            controlsOverlay->setBounds (fullBounds);
        if (helpOverlay != nullptr)
            helpOverlay->setBounds (fullBounds);
        if (savePrompt != nullptr)
            savePrompt->setBounds (fullBounds);
    }

    bool MrSootherView::anyModalOverlayOpen() const noexcept
    {
        return isControlsDrawerOpen() || isHelpOpen() || (savePrompt != nullptr && savePrompt->isVisible());
    }

    void MrSootherView::resized()
    {
        updateMap();
        buildLayout();
        layoutChildOverlays();
    }

    juce::Point<float> MrSootherView::toDesign (juce::Point<float> d) const noexcept
    {
        return { (d.x - map.ox) / std::max (0.01f, map.s), (d.y - map.oy) / std::max (0.01f, map.s) };
    }

    juce::Point<float> MrSootherView::nodePosition (int band) const noexcept
    {
        const int shape = juce::roundToInt (bandValue (band, sd::bShape));
        const double r = static_cast<double> (uiSt.plotRangeDb);
        const double yDb = shapeUsesSens (shape) ? static_cast<double> (bandValue (band, sd::bSens)) : (-r * 0.52);
        return { freqToPlotX (bandValue (band, sd::bFreq)), dbToPlotY (yDb, r) };
    }

    int MrSootherView::hitNode (juce::Point<float> p) const noexcept
    {
        // Selected band checked first so overlapping selected handles stay immediately reachable
        if (selBand >= 0 && selBand < sd::bandCount && bandOnNow (selBand))
        {
            const auto np = nodePosition (selBand);
            const float d2 = (np.x - p.x) * (np.x - p.x) + (np.y - p.y) * (np.y - p.y);
            if (d2 <= 13.0f * 13.0f)
                return selBand;
        }
        int best = -1;
        float bestD2 = 12.5f * 12.5f;
        for (int b = 0; b < sd::bandCount; ++b)
        {
            if (! bandOnNow (b))
                continue;
            const auto np = nodePosition (b);
            const float d2 = (np.x - p.x) * (np.x - p.x) + (np.y - p.y) * (np.y - p.y);
            if (d2 <= bestD2)
            {
                bestD2 = d2;
                best = b;
            }
        }
        return best;
    }

    int MrSootherView::hitIndexAt (juce::Point<float> p) const noexcept
    {
        const bool blockTilt = tiltOpen && tiltRect.contains (p);
        const bool blockPreset = uiSt.presetDrawerOpen && presetOverlayRect.contains (p);
        for (int i = static_cast<int> (hits.size()) - 1; i >= 0; --i)
        {
            const auto& h = hits[static_cast<size_t> (i)];
            if (h.kind == Kind::label || ! h.r.contains (p))
                continue;
            if ((blockTilt || blockPreset) && ! h.overlay)
                continue;
            return i;
        }
        return -1;
    }

    void MrSootherView::addChip (juce::Rectangle<float> r, Act a, const juce::String& text, const juce::String& tip,
                                 bool on, int arg, bool enabled, int accentKind)
    {
        Hit h;
        h.r = r; h.kind = Kind::chip; h.act = a; h.arg = arg; h.text = text; h.tip = tip;
        h.on = on; h.enabled = enabled; h.accentKind = accentKind;
        hits.push_back (std::move (h));
    }

    void MrSootherView::addParamSeg (juce::Rectangle<float> r, int paramIndex, int value, const juce::String& text,
                                     const juce::String& tip, bool enabled, bool forceOn, int accentKind)
    {
        Hit h;
        h.r = r; h.kind = Kind::seg; h.param = paramIndex; h.arg = value; h.text = text; h.tip = tip;
        h.enabled = enabled; h.accentKind = accentKind;
        h.on = forceOn || (enabled && juce::roundToInt (param (paramIndex)) == value);
        hits.push_back (std::move (h));
    }

    void MrSootherView::addDial (juce::Rectangle<float> r, int paramIndex, const juce::String& label, const juce::String& tip, int accentKind)
    {
        Hit h;
        h.r = r; h.kind = Kind::dial; h.param = paramIndex; h.text = label; h.tip = tip; h.accentKind = accentKind;
        hits.push_back (std::move (h));
    }

    void MrSootherView::addSlider (juce::Rectangle<float> r, int paramIndex, const juce::String& label, const juce::String& tip, bool dim)
    {
        Hit h;
        h.r = r; h.kind = Kind::slider; h.param = paramIndex; h.text = label; h.tip = tip; h.dim = dim; h.accentKind = 1;
        hits.push_back (std::move (h));
    }

    void MrSootherView::addField (juce::Rectangle<float> r, int paramIndex, const juce::String& label, const juce::String& tip, bool dim)
    {
        Hit h;
        h.r = r; h.kind = Kind::field; h.param = paramIndex; h.text = label; h.tip = tip; h.dim = dim; h.accentKind = 3;
        hits.push_back (std::move (h));
    }

    void MrSootherView::buildLayout()
    {
        updateMap();
        hits.clear();

        plotBoxRect = { 22.0f, 113.0f, 674.0f, 212.0f };
        plotGridRect = { kPlotX, kPlotY, kPlotW, kPlotH };
        monitorReadoutRect = { 38.0f, 234.0f, 641.0f, 22.0f };
        presetOverlayRect = uiSt.presetDrawerOpen ? juce::Rectangle<float> (20.0f, 68.0f, 360.0f, 526.0f) : juce::Rectangle<float>();
        tiltRect = tiltOpen ? juce::Rectangle<float> (140.0f, 152.0f, 680.0f, 294.0f) : juce::Rectangle<float>();

        const bool monitorOn = uiSt.viewMode == 1;
        const bool ll = param (sd::lowLatencyIndex) >= 0.5f;
        const int activeBand = juce::jlimit (0, sd::bandCount - 1, selBand);

        // ---- 1. Header hit targets (scaled by kHdrScale matching v5.1 spec)
        auto hdrR = [] (float x, float y, float w, float h) -> juce::Rectangle<float>
        {
            return { x * kHdrScale, y * kHdrScale, w * kHdrScale, h * kHdrScale };
        };
        addChip (hdrR (216.0f, 10.0f, 34.0f, 33.0f), Act::prev, {}, "Previous preset");
        addChip (hdrR (250.0f, 10.0f, 215.0f, 33.0f), Act::presetMenu, presetLabel, "Search and recall presets (44 factory + user)");
        addChip (hdrR (465.0f, 10.0f, 34.0f, 33.0f), Act::next, {}, "Next preset");
        addChip (hdrR (506.0f, 10.0f, 34.0f, 33.0f), Act::restore, {}, "Restore current preset");
        addChip (hdrR (561.0f, 10.0f, 36.0f, 33.0f), Act::slotA, "A", "Compare bank A", activeAbSlot == 0);
        addChip (hdrR (597.0f, 10.0f, 36.0f, 33.0f), Act::slotB, "B", "Compare bank B", activeAbSlot == 1);
        addChip (hdrR (640.0f, 10.0f, 65.0f, 33.0f), Act::copyAb, {}, activeAbSlot == 0 ? "Copy bank A to B" : "Copy bank B to A");
        addChip (hdrR (724.0f, 10.0f, 122.0f, 33.0f), Act::power, bypassed ? "Bypassed" : "Active", "Active / Bypass (delay-aligned)", ! bypassed);

        // ---- 2. Upper-left card header controls
        addChip ({ 23.0f, 79.0f, 53.0f, 26.0f }, Act::viewDesk, "Desk", "Spectrum Desk: live spectrum, sensitivity, cut and band handles", ! monitorOn, 0, true, 0);
        addChip ({ 80.0f, 79.0f, 73.0f, 26.0f }, Act::viewMonitor, "Monitor", "Mastering Monitor: stereo VU, RMS, peak and 6 s reduction history", monitorOn, 0, true, 0);
        if (! monitorOn)
            addChip ({ 321.0f, 77.0f, 68.0f, 30.0f }, Act::toggleInput, "Input", "Toggle live input spectrum trace", showInput, 0, true, 1);
        addChip ({ 552.0f, 79.0f, 59.0f, 26.0f }, Act::hold, holdActive ? "Held" : "Hold", "Freeze displayed analysis while audio continues", holdActive, 0, true, 2);
        addChip ({ 616.0f, 79.0f, 79.0f, 26.0f }, Act::rangeMenu, plusMinusChar() + juce::String (uiSt.plotRangeDb) + " dB  " + caretChar(),
                 "Display range: 3, 6, 9, 12 or 18 dB");

        // Monitor clip reset area
        if (monitorOn)
            addChip (monitorReadoutRect, Act::clipReset, {}, "Click to reset peak hold and clip latches");

        // ---- 3. Band strip inside upper-left card (y=335, h=29)
        for (int b = 0; b < sd::bandCount; ++b)
        {
            const float x = 23.0f + 36.0f * static_cast<float> (b);
            const bool isOn = bandOnNow (b);
            addChip ({ x, 335.0f, 31.0f, 29.0f }, Act::bandSelect, juce::String (b + 1),
                     isOn ? ("Band " + juce::String (b + 1) + " (active)") : ("Band " + juce::String (b + 1) + " (off - click to inspect)"),
                     activeBand == b, b, true, 3);
            hits.back().dim = ! isOn;
        }
        const bool full = bandsInUse() >= sd::bandCount;
        addChip ({ 316.0f, 335.0f, 91.0f, 29.0f }, Act::addBand, "+ Add band",
                 full ? "All 8 bands are active. Disable or remove one to free a slot." : "Add a Bell target in the first free slot",
                 false, 0, ! full, 0);
        // Clickable status text at right of band strip opens host sidechain key selector
        addChip ({ 530.0f, 335.0f, 162.0f, 29.0f }, Act::keyMenu, {}, "Choose external sidechain key track");

        // ---- 4. Upper-right card (716, 69, 232, 307)
        addParamSeg ({ 728.0f, 80.0f, 102.0f, 25.0f }, sd::modeIndex, 0, "Soft", "Soft: adaptive relative prominence", true, false, 0);
        addParamSeg ({ 834.0f, 80.0f, 102.0f, 25.0f }, sd::modeIndex, 1, "Hard", "Hard: level-dependent firmer onset", true, false, 0);

        const bool keyUsable = param (sd::keyModeIndex) >= 0.5f && keyStatusNow() != sd::KeyStatus::missing;
        const bool bandUsable = bandOnNow (activeBand);
        addChip ({ 728.0f, 112.0f, 49.0f, 25.0f }, Act::auditNormal, "Mix", "Normal program output", audition == sd::AuditionMode::normal, 0, true, 1);
        addChip ({ 781.0f, 112.0f, 49.0f, 25.0f }, Act::auditDelta, "Delta", "Delta: listen only to what is being removed (transient, never exported)",
                 audition == sd::AuditionMode::delta, 0, ! bypassed, 2);
        addChip ({ 834.0f, 112.0f, 49.0f, 25.0f }, Act::auditKey, "Key",
                 keyUsable ? "Key: monitor connected external sidechain (transient, never exported)" : "Choose External and select a key track first",
                 audition == sd::AuditionMode::keyListen, 0, ! bypassed && keyUsable, 2);
        addChip ({ 887.0f, 112.0f, 49.0f, 25.0f }, Act::auditBand, "Band",
                 bandUsable ? "Band: preview the selected band region (transient, never exported)" : "Enable the selected band to preview it",
                 audition == sd::AuditionMode::bandListen, 0, ! bypassed && bandUsable, 2);

        addParamSeg ({ 728.0f, 153.0f, 102.0f, 25.0f }, sd::stereoModeIndex, 0, "L/R", "Left / Right channel processing", true, false, 0);
        addParamSeg ({ 834.0f, 153.0f, 102.0f, 25.0f }, sd::stereoModeIndex, 1, "M/S", "Mid / Side reversible matrix processing", true, false, 0);

        addSlider ({ 729.0f, 185.0f, 206.0f, 30.0f }, sd::linkIndex, "Link", "Stereo detector link (0% independent, 100% shared)");
        addSlider ({ 729.0f, 219.0f, 206.0f, 30.0f }, sd::focusIndex, "Focus", "Stereo focus (-100% left/mid only, +100% right/side only)");

        addParamSeg ({ 728.0f, 255.0f, 102.0f, 25.0f }, sd::keyModeIndex, 0, "Internal", "Internal: self-keyed from program audio", true, false, 1);
        addParamSeg ({ 834.0f, 255.0f, 102.0f, 25.0f }, sd::keyModeIndex, 1, "External", "External: duck from host sidechain key (right-click or click status to choose key)", true, false, 1);

        addParamSeg ({ 728.0f, 287.0f, 52.0f, 25.0f }, sd::qualityIndex, 0, "Normal", ll ? "Held at Normal while Low Latency is active" : "Normal quality (N/4 hop)", ! ll, false, 0);
        addParamSeg ({ 784.0f, 287.0f, 52.0f, 25.0f }, sd::qualityIndex, 1, "High",   ll ? "Held at Normal while Low Latency is active" : "High quality (N/8 hop)",   ! ll, false, 0);
        addParamSeg ({ 840.0f, 287.0f, 52.0f, 25.0f }, sd::qualityIndex, 2, "Ultra",  ll ? "Held at Normal while Low Latency is active" : "Ultra quality (N/16 hop)", ! ll, false, 0);
        addChip ({ 896.0f, 287.0f, 40.0f, 25.0f }, Act::qualityLock, "Lock", "Preserve Quality and Phase across preset recall", uiSt.qualityLock, 0, true, 2);

        addParamSeg ({ 728.0f, 319.0f, 64.5f, 25.0f }, sd::phaseIndex, 0, "Minimum", ll ? "Held at Minimum while Low Latency is active" : "Minimum phase (causal)", ! ll, false, 0);
        addParamSeg ({ 796.5f, 319.0f, 64.5f, 25.0f }, sd::phaseIndex, 1, "Linear",  ll ? "Held at Minimum while Low Latency is active" : "Linear phase (symmetric)", ! ll, false, 0);
        addChip ({ 866.0f, 319.0f, 70.0f, 25.0f }, Act::lowLatencyToggle, "Low Lat",
                 "Zero-latency 24-cell tracking path (0 samples; restores previous Quality/Phase when turned off)", ll, 0, true, 2);
        addChip ({ 874.0f, 349.0f, 62.0f, 20.0f }, Act::latencyLock, "LL lock", "Preserve Low Latency tracking mode across preset recall", uiSt.lowLatencyLock, 0, true, 2);

        // ---- 5. Persistent Band Inspector Card (12, 386, 936, 79)
        {
            const bool on = bandOnNow (activeBand);
            const int shape = juce::roundToInt (bandValue (activeBand, sd::bShape));
            const bool useS = shapeUsesSens (shape);
            const bool useQ = shapeUsesQ (shape);
            const bool useSl = shapeUsesSlope (shape);

            addChip ({ 28.0f, 421.0f, 69.0f, 30.0f }, Act::bandOn, on ? "On" : "Off",
                     "Enable or disable Band " + juce::String (activeBand + 1) + " without losing its settings", on, activeBand, true, 3);
            addChip ({ kFieldX[0], 421.0f, kFieldW[0], 30.0f }, Act::shapeMenu,
                     kShapeNames[static_cast<size_t> (juce::jlimit (0, 7, shape))], "Band detector shape");
            addField ({ kFieldX[1], 421.0f, kFieldW[1], 30.0f }, sd::bandParam (activeBand, sd::bFreq), "Frequency",
                      "Band center or corner frequency (drag vertically or click to type)", ! on);
            addField ({ kFieldX[2], 421.0f, kFieldW[2], 30.0f }, sd::bandParam (activeBand, sd::bSens), "Sensitivity",
                      useS ? "Detector sensitivity weighting (never boosts program audio)" : "Fixed-mask shape (stored sensitivity kept for shape switches)", ! on || ! useS);
            addField ({ kFieldX[3], 421.0f, kFieldW[3], 30.0f }, sd::bandParam (activeBand, sd::bQ), "Q",
                      useQ ? "Band Q width" : "Not used by this shape", ! on || ! useQ);
            addField ({ kFieldX[4], 421.0f, kFieldW[4], 30.0f }, sd::bandParam (activeBand, sd::bSlope), "Slope",
                      useSl ? "Edge slope in dB/oct" : "Not used by this shape", ! on || ! useSl);
            addField ({ kFieldX[5], 421.0f, kFieldW[5], 30.0f }, sd::bandParam (activeBand, sd::bFocus), "Focus",
                      "Band stereo focus (-100% left/mid, +100% right/side)", ! on);
            addChip ({ 848.0f, 421.0f, 84.0f, 30.0f }, Act::removeBand, "Remove",
                     "Disable selected band slot (never renumbers automation IDs)", false, activeBand, on, 0);
        }

        // ---- 6. Six Main Dials Card (12, 475, 936, 125)
        struct DialDef { int idx; const char* name; const char* tip; int accentKind; };
        constexpr std::array<DialDef, 6> kDials {{
            { sd::depthIndex,     "Depth",   "Overall detector reduction strength (0% = zero reduction)", 0 },
            { sd::detailIndex,    "Detail",  "Broad balancing (0%) to narrow resonance cuts (100%)",      1 },
            { sd::attackMsIndex,  "Attack",  "Cut onset time in ms (before frequency tilt)",              4 },
            { sd::releaseMsIndex, "Release", "Cut recovery time in ms (before frequency tilt)",           5 },
            { sd::maxCutDbIndex,  "Max Cut", "Maximum cut cap in dB (0 = Off, 30 dB safety ceiling)",     2 },
            { sd::mixIndex,       "Mix",     "Wet/dry blend (0% dry to 100% wet)",                        0 }
        }};
        for (size_t i = 0; i < kDials.size(); ++i)
        {
            const float cx = kDialX[i];
            addDial ({ cx - 42.0f, 496.0f, 84.0f, 74.0f }, kDials[i].idx, kDials[i].name, kDials[i].tip, kDials[i].accentKind);
            addField ({ cx - 47.0f, 572.0f, 94.0f, 21.0f }, kDials[i].idx, kDials[i].name, "Click to type exact " + juce::String (kDials[i].name));
        }
        addChip ({ 745.0f, 492.0f, 185.0f, 29.0f }, Act::tilt, "Tilt, range & gain", "Frequency tilts, detector window edges, wet trim and output", tiltOpen);
        addChip ({ 745.0f, 528.0f, 185.0f, 29.0f }, Act::allControls, "All controls", "Open scrollable drawer for all 80 parameters", isControlsDrawerOpen());
        addField ({ 768.0f, 567.0f, 140.0f, 22.0f }, sd::outDbIndex, "Output", "Final output gain in dB (drag or click to type)");

        // ---- 7. Unified Footer (12, 605, 936, 41)
        addChip ({ 12.0f, 614.0f, 118.0f, 25.0f }, Act::allControls, "Controls " + dotChar() + " 80", "Open scrollable drawer for all 80 parameters", isControlsDrawerOpen());
        addChip ({ 135.0f, 614.0f, 43.0f, 25.0f }, Act::initPreset, "Init", "Initialize sound parameters to native defaults");
        addChip ({ 183.0f, 614.0f, 61.0f, 25.0f }, Act::savePreset, "Save", "Save current settings as a user preset");
        addChip ({ 247.0f, 614.0f, 60.0f, 25.0f }, Act::deletePreset, "Delete", "Delete active user preset (factory presets are read-only)", false, 0, activePresetIsUser());
        addChip ({ 316.0f, 614.0f, 68.0f, 25.0f }, Act::help, "Help", "Open Mr. Soother guide and walkthroughs", isHelpOpen());
        addChip ({ 394.0f, 614.0f, 168.0f, 25.0f }, Act::lookMenu, currentLook().name, "Switch active Look (all 14 factory + custom Looks)");
        addChip ({ 572.0f, 614.0f, 34.0f, 25.0f }, Act::undo, {}, "Undo (Ctrl+Z)", false, 0, studio.canUndo());
        addChip ({ 609.0f, 614.0f, 34.0f, 25.0f }, Act::redo, {}, "Redo (Ctrl+Shift+Z)", false, 0, studio.canRedo());
        addChip ({ 656.0f, 613.0f, 144.0f, 28.0f }, Act::clipReset, {}, "Post-output peak level (click to clear clip latch)");
        addChip ({ 810.0f, 614.0f, 96.0f, 25.0f }, Act::zoomMenu, juce::String (juce::roundToInt (currentScale() * 100.0f)) + "%", "Window scale 50% - 200%");

        // ---- 8. Preset Studio owner-contained overlay
        if (uiSt.presetDrawerOpen && ! presetOverlayRect.isEmpty())
        {
            const auto pr = presetOverlayRect;
            auto markOverlay = [&] () { hits.back().overlay = true; };
            addChip ({ pr.getRight() - 68.0f, pr.getY() + 10.0f, 54.0f, 22.0f }, Act::presetClose, "Close", "Close preset browser"); markOverlay();
            const auto cats = categories();
            const float cx = pr.getX() + 14.0f, cy = pr.getY() + 76.0f;
            for (int i = 0; i < cats.size(); ++i)
            {
                const int col = i % 4, row = i / 4;
                addChip ({ cx + 84.0f * static_cast<float> (col), cy + 23.0f * static_cast<float> (row), 80.0f, 20.0f },
                         Act::category, cats[i], "Filter by " + cats[i], categoryIndex == i, i);
                markOverlay();
            }
            const int catRows = (cats.size() + 3) / 4;
            const float listTop = cy + 23.0f * static_cast<float> (catRows) + 8.0f;
            const auto vis = visiblePresets();
            const int maxRows = 12;
            presetScroll = juce::jlimit (0, std::max (0, static_cast<int> (vis.size()) - maxRows), presetScroll);
            for (int i = 0; i < maxRows; ++i)
            {
                const int k = presetScroll + i;
                if (k >= static_cast<int> (vis.size()))
                    break;
                const int idx = vis[static_cast<size_t> (k)];
                const auto& pe = presetEntries[static_cast<size_t> (idx)];
                addChip ({ pr.getX() + 14.0f, listTop + 24.0f * static_cast<float> (i), pr.getWidth() - 56.0f, 22.0f },
                         Act::presetRow, pe.name, pe.description.isNotEmpty() ? pe.description : pe.name,
                         idx == selectedPresetRow || idx == activePresetIndex, idx);
                markOverlay();
                addChip ({ pr.getRight() - 38.0f, listTop + 24.0f * static_cast<float> (i), 24.0f, 22.0f },
                         Act::presetStar, starChar (isFavourite (pe.id)), "Toggle favourite", isFavourite (pe.id), idx, true, 2);
                markOverlay();
            }
            const bool userSel = selectedPresetRow >= 0
                              && static_cast<size_t> (selectedPresetRow) < presetEntries.size()
                              && ! presetEntries[static_cast<size_t> (selectedPresetRow)].readOnly;
            const float by = pr.getBottom() - (previewing ? 86.0f : 58.0f);
            addChip ({ pr.getX() + 14.0f,  by, 104.0f, 22.0f }, Act::presetSave, "Save As", "Save current settings"); markOverlay();
            addChip ({ pr.getX() + 126.0f, by, 104.0f, 22.0f }, Act::presetRename, "Rename", "Rename selected user preset", false, 0, userSel); markOverlay();
            addChip ({ pr.getX() + 238.0f, by, 108.0f, 22.0f }, Act::presetDelete, "Delete", "Delete selected user preset", false, 0, userSel); markOverlay();
            addChip ({ pr.getX() + 14.0f,  by + 28.0f, 160.0f, 22.0f }, Act::presetDefault, "Set default", "Set selected preset as default"); markOverlay();
            addChip ({ pr.getX() + 186.0f, by + 28.0f, 160.0f, 22.0f }, Act::presetRestore, "Restore", "Reload selected preset"); markOverlay();
            if (previewing)
            {
                addChip ({ pr.getX() + 14.0f,  by + 56.0f, 160.0f, 22.0f }, Act::presetCommit, "Commit", "Keep previewed preset", true); markOverlay();
                addChip ({ pr.getX() + 186.0f, by + 56.0f, 160.0f, 22.0f }, Act::presetCancel, "Cancel preview", "Restore prior settings"); markOverlay();
            }
        }

        // ---- 9. Tilt, Range & Gain owner-contained overlay
        if (tiltOpen && ! tiltRect.isEmpty())
        {
            const float colW = (tiltRect.getWidth() - 48.0f) * 0.5f;
            const float lx = tiltRect.getX() + 16.0f, rx = lx + colW + 16.0f;
            float y = tiltRect.getY() + 44.0f;
            struct S { int p; const char* label; const char* tip; };
            const S leftCol[] {
                { sd::tiltDetailLoIndex,  "Detail tilt low",  "Percentage points added to Detail below 500 Hz" },
                { sd::tiltDetailHiIndex,  "Detail tilt high", "Percentage points added to Detail above 2 kHz" },
                { sd::tiltAttackLoIndex,  "Attack tilt low",  "Octaves of time for Attack below 500 Hz" },
                { sd::tiltAttackHiIndex,  "Attack tilt high", "Octaves of time for Attack above 2 kHz" },
                { sd::tiltReleaseLoIndex, "Release tilt low", "Octaves of time for Release below 500 Hz" },
                { sd::tiltReleaseHiIndex, "Release tilt high","Octaves of time for Release above 2 kHz" }
            };
            const S rightCol[] {
                { sd::lowHzIndex,     "Window low",  "Lowest frequency the detector acts on" },
                { sd::highHzIndex,    "Window high", "Highest frequency the detector acts on" },
                { sd::wetTrimDbIndex, "Wet trim",    "Level of processed wet signal before Mix" },
                { sd::outDbIndex,     "Output",      "Final output gain" }
            };
            for (const auto& s : leftCol)
            {
                addSlider ({ lx, y, colW, 34.0f }, s.p, s.label, s.tip);
                hits.back().overlay = true;
                y += 38.0f;
            }
            y = tiltRect.getY() + 44.0f;
            for (const auto& s : rightCol)
            {
                addSlider ({ rx, y, colW, 34.0f }, s.p, s.label, s.tip);
                hits.back().overlay = true;
                y += 38.0f;
            }
            addChip ({ tiltRect.getRight() - 82.0f, tiltRect.getY() + 10.0f, 68.0f, 24.0f }, Act::tilt, "Close", "Close Tilt, range & gain");
            hits.back().overlay = true;
        }

        if (focusHit >= static_cast<int> (hits.size()))
            focusHit = -1;
    }

    // =========================================================================================
    // Status helpers
    sd::KeyStatus MrSootherView::keyStatusNow() const noexcept
    {
        if (param (sd::keyModeIndex) < 0.5f)
            return sd::KeyStatus::internal;
        if (previewActive && previewKeyForced)
            return previewKey;
        if (testTelInjected)
            return tel.keyStatus;
        if (const auto* e = effectConst(); e != nullptr && e->sidechain <= 0)
            return sd::KeyStatus::missing;
        if (previewActive)
            return sd::KeyStatus::connectedActive;
        return tel.keyStatus == sd::KeyStatus::internal ? sd::KeyStatus::missing : tel.keyStatus;
    }

    juce::String MrSootherView::statusBannerText() const
    {
        if (bypassed)
            return "Bypassed";
        if (audition == sd::AuditionMode::delta)
            return "Delta listen";
        if (audition == sd::AuditionMode::keyListen)
            return "Key listen";
        if (audition == sd::AuditionMode::bandListen)
            return "Band listen";
        if (param (sd::keyModeIndex) >= 0.5f)
        {
            const auto ks = keyStatusNow();
            if (ks == sd::KeyStatus::missing)
                return "Choose a key";
            if (ks == sd::KeyStatus::connectedSilent)
                return "Key silent";
            return "Key connected";
        }
        return "Internal detection";
    }

    juce::String MrSootherView::latencyLabelText() const
    {
        const bool ll = param (sd::lowLatencyIndex) >= 0.5f;
        if (ll)
            return "0 smp " + dotChar() + " Tracking";
        const auto& t = displayedTelemetry();
        const int lat = (previewActive || (! testTelInjected && t.latencySamples <= 0))
            ? sd::latencyFor (48000.0, false)
            : t.latencySamples;
        const float ms = (previewActive || (! testTelInjected && t.latencyMs <= 0.0f))
            ? (1000.0f * static_cast<float> (lat) / 48000.0f)
            : t.latencyMs;
        return juce::String (lat) + " smp " + dotChar() + " " + juce::String (ms, 1) + " ms";
    }

    juce::Colour MrSootherView::accentForKind (int accentKind, int bandArg) const noexcept
    {
        if (bypassed)
            return colour::textDim;
        switch (accentKind)
        {
            case 1: return aquaToken();
            case 2: return goldToken();
            case 3: return bandTint (bandArg >= 0 ? bandArg : selBand);
            case 4: return blueToken();
            case 5: return purpleToken();
            default: return colour::accent;
        }
    }

    void MrSootherView::applyDragValue (int paramIndex, float normalized)
    {
        const auto* sp = specAt (paramIndex);
        if (sp == nullptr)
            return;
        double v = fromNorm (*sp, normalized);
        if (paramIndex == sd::maxCutDbIndex)
        {
            if (v < 0.05) v = 0.0;
            else if (v < 0.1) v = 0.1;
            else v = std::round (v * 10.0) / 10.0;
        }
        else
        {
            const juce::String unit (sp->unit);
            if (unit == "%" || unit == "dB/oct")
                v = std::round (v);
            else if (unit == "dB" || unit == "oct")
                v = std::round (v * 10.0) / 10.0;
            else if (unit == "Hz")
                v = std::round (v);
            else if (paramIndex == sd::attackMsIndex)
                v = std::round (v * 10.0) / 10.0;
            else if (paramIndex == sd::releaseMsIndex)
                v = std::round (v);
            else
                v = std::round (v * 100.0) / 100.0;
        }
        setParam (paramIndex, static_cast<float> (v), false);
    }

    // =========================================================================================
    // Painting
    void MrSootherView::paint (juce::Graphics& g)
    {
        updateMap();
        g.fillAll (plotSurface());
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::scale (map.s).translated (map.ox, map.oy));

        // Outer chassis (960 x 646, rx=14)
        g.setColour (chassisBase());
        g.fillRoundedRectangle (1.0f, 1.0f, 958.0f, 644.0f, 14.0f);
        g.setColour (strongStroke());
        g.drawRoundedRectangle (1.0f, 1.0f, 958.0f, 644.0f, 14.0f, 1.2f);

        paintHeader (g);
        paintDeskAndMonitorCard (g);
        paintRoutingCard (g);
        paintBandInspectorCard (g);
        paintMainDialsCard (g);
        paintFooter (g);

        // Paint non-overlay interactive hits that delegate custom painting
        for (int i = 0; i < static_cast<int> (hits.size()); ++i)
            if (! hits[static_cast<size_t> (i)].overlay)
                paintHit (g, hits[static_cast<size_t> (i)], i);

        // Owner-contained non-modal overlays
        if (uiSt.presetDrawerOpen && ! presetOverlayRect.isEmpty())
        {
            paintPresetOverlay (g);
            for (int i = 0; i < static_cast<int> (hits.size()); ++i)
                if (hits[static_cast<size_t> (i)].overlay)
                    paintHit (g, hits[static_cast<size_t> (i)], i);
        }
        else if (tiltOpen && ! tiltRect.isEmpty())
        {
            paintTiltOverlay (g);
            for (int i = 0; i < static_cast<int> (hits.size()); ++i)
                if (hits[static_cast<size_t> (i)].overlay)
                    paintHit (g, hits[static_cast<size_t> (i)], i);
        }
    }

    void MrSootherView::paintHeader (juce::Graphics& g)
    {
        // Top header bar (0, 0, 960, 58)
        {
            juce::Path topBar;
            topBar.addRoundedRectangle (2.0f, 2.0f, 956.0f, 56.0f, 12.0f, 12.0f, true, true, false, false);
            g.setColour (cardSurface());
            g.fillPath (topBar);
        }
        g.setColour (hairLine());
        g.drawLine (3.0f, 58.0f, 957.0f, 58.0f, 1.0f);

        const bool small = isCompact();
        juce::Graphics::ScopedSaveState hdrState (g);
        g.addTransform (juce::AffineTransform::scale (kHdrScale));

        // Identity badge (13, 10, 33, 33, rx=8) + wave-sine icon
        g.setColour (cardSurface().interpolatedWith (colour::accent, 0.12f));
        g.fillRoundedRectangle (13.0f, 10.0f, 33.0f, 33.0f, 8.0f);
        g.setColour (cardSurface().interpolatedWith (colour::accent, 0.34f));
        g.drawRoundedRectangle (13.0f, 10.0f, 33.0f, 33.0f, 8.0f, 1.0f);
        drawSvg24 (g, waveSinePath(), { 18.5f, 15.5f, 22.0f, 22.0f }, colour::accent, 1.85f);

        // Title and subtitle
        g.setColour (colour::text);
        drawFit (g, "Mr. Soother", { 55.0f, small ? 11.0f : 7.0f, 154.0f, small ? 30.0f : 22.0f },
                 juce::Justification::centredLeft, small ? 19.5f : 16.8f, Weight::semibold, map.s * kHdrScale, 9.0f);
        if (! small)
        {
            g.setColour (readableOn (cardSurface()));
            drawFit (g, "Adaptive resonance control", { 55.0f, 28.0f, 156.0f, 15.0f },
                     juce::Justification::centredLeft, 10.7f, Weight::medium, map.s * kHdrScale, 7.5f);
        }

        // Preset selector container (216, 10, 283, 33, rx=7)
        g.setColour (colour::control);
        g.fillRoundedRectangle (216.0f, 10.0f, 283.0f, 33.0f, 7.0f);
        g.setColour (strongStroke());
        g.drawRoundedRectangle (216.0f, 10.0f, 283.0f, 33.0f, 7.0f, 1.0f);
        g.setColour (hairLine());
        g.drawLine (250.0f, 15.0f, 250.0f, 38.0f, 1.0f);
        g.drawLine (465.0f, 15.0f, 465.0f, 38.0f, 1.0f);

        tabler::draw (g, tabler::Icon::chevronLeft,  { 225.0f, 18.5f, 16.0f, 16.0f }, colour::text, 1.8f);
        tabler::draw (g, tabler::Icon::chevronRight, { 474.0f, 18.5f, 16.0f, 16.0f }, colour::text, 1.8f);
        tabler::draw (g, tabler::Icon::search,       { 257.0f, 19.5f, 14.0f, 14.0f }, colour::textDim, 1.8f);
        drawSvg24 (g, chevronDownPath(),             { 444.0f, 19.5f, 14.0f, 14.0f }, colour::textDim, 1.8f);

        const juce::String shownPreset = presetLabelOverride.isNotEmpty() ? presetLabelOverride : presetLabel;
        g.setColour (colour::text);
        drawFit (g, shownPreset, { 276.0f, 11.0f, 166.0f, 31.0f }, juce::Justification::centredLeft,
                 small ? 14.2f : 12.2f, Weight::semibold, map.s * kHdrScale, 8.5f);

        // Restore icon button (506, 10, 34, 33, rx=7)
        g.setColour (colour::control);
        g.fillRoundedRectangle (506.0f, 10.0f, 34.0f, 33.0f, 7.0f);
        g.setColour (strongStroke());
        g.drawRoundedRectangle (506.0f, 10.0f, 34.0f, 33.0f, 7.0f, 1.0f);
        tabler::draw (g, tabler::Icon::restore, { 514.5f, 18.0f, 17.0f, 17.0f }, colour::text, 1.8f);

        // Divider
        g.setColour (hairLine());
        g.drawLine (550.0f, 13.0f, 550.0f, 40.0f, 1.0f);

        // A/B selector (561, 10, 72, 33, rx=7)
        g.setColour (plotSurface());
        g.fillRoundedRectangle (561.0f, 10.0f, 72.0f, 33.0f, 7.0f);
        g.setColour (strongStroke());
        g.drawRoundedRectangle (561.0f, 10.0f, 72.0f, 33.0f, 7.0f, 1.0f);
        g.setColour (colour::accent);
        g.fillRoundedRectangle (564.0f + 33.0f * static_cast<float> (activeAbSlot), 13.0f, 33.0f, 27.0f, 5.0f);
        for (int b = 0; b < 2; ++b)
        {
            g.setColour (b == activeAbSlot ? textOnColour (colour::accent) : colour::textDim);
            drawFit (g, b == 0 ? "A" : "B", { 564.0f + 33.0f * static_cast<float> (b), 13.0f, 33.0f, 27.0f },
                     juce::Justification::centred, small ? 14.5f : 12.8f, Weight::semibold, map.s * kHdrScale, 8.5f);
        }

        // Directional Copy button (640, 10, 65, 33, rx=7)
        g.setColour (colour::control);
        g.fillRoundedRectangle (640.0f, 10.0f, 65.0f, 33.0f, 7.0f);
        g.setColour (strongStroke());
        g.drawRoundedRectangle (640.0f, 10.0f, 65.0f, 33.0f, 7.0f, 1.0f);
        g.setColour (colour::text);
        drawFit (g, activeAbSlot == 0 ? "A" : "B", { 644.0f, 12.0f, 20.0f, 29.0f }, juce::Justification::centred, 12.8f, Weight::semibold, map.s * kHdrScale, 8.5f);
        tabler::draw (g, tabler::Icon::copyArrowRight, { 665.5f, 19.5f, 14.0f, 14.0f }, colour::text, 1.8f);
        drawFit (g, activeAbSlot == 0 ? "B" : "A", { 681.0f, 12.0f, 20.0f, 29.0f }, juce::Justification::centred, 12.8f, Weight::semibold, map.s * kHdrScale, 8.5f);

        // Divider
        g.setColour (hairLine());
        g.drawLine (716.0f, 13.0f, 716.0f, 40.0f, 1.0f);

        // Active / Bypass label + pill switch
        g.setColour (bypassed ? colour::textDim : colour::text);
        drawFit (g, bypassed ? (small ? "Bypass" : "Bypassed") : "Active", { 722.0f, 12.0f, 70.0f, 29.0f },
                 juce::Justification::centredRight, small ? 14.0f : 12.6f, Weight::semibold, map.s * kHdrScale, 8.5f);
        const bool isOn = ! bypassed;
        g.setColour (isOn ? colour::accent : colour::control);
        g.fillRoundedRectangle (800.0f, 16.0f, 44.0f, 21.0f, 10.5f);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (800.0f, 16.0f, 44.0f, 21.0f, 10.5f, 1.0f);
        const float thumbX = isOn ? 833.0f : 811.0f;
        g.setColour (isOn ? textOnColour (colour::accent) : colour::textDim);
        g.fillEllipse (thumbX - 7.2f, 26.5f - 7.2f, 14.4f, 14.4f);
    }

    void MrSootherView::paintDeskAndMonitorCard (juce::Graphics& g)
    {
        // Card frame (12, 69, 694, 307, rx=10)
        g.setColour (cardSurface());
        g.fillRoundedRectangle (12.0f, 69.0f, 694.0f, 307.0f, 10.0f);
        g.setColour (hairLine());
        g.drawRoundedRectangle (12.0f, 69.0f, 694.0f, 307.0f, 10.0f, 1.0f);

        const bool monitorOn = uiSt.viewMode == 1;
        if (! monitorOn)
        {
            struct Leg { float x; juce::Colour c; const char* name; bool dim; };
            const Leg items[] {
                { 170.0f, colour::accent, "Sensitivity", false },
                { 268.0f, goldToken(),    "Cut",         false },
                { 326.0f, showInput ? aquaToken() : colour::textDim, "Input", ! showInput }
            };
            for (const auto& it : items)
            {
                g.setColour (it.c);
                g.drawLine (it.x, 92.0f, it.x + 14.0f, 92.0f, 2.0f);
                g.setColour (it.dim ? colour::textDim : colour::text);
                drawFit (g, it.name, { it.x + 20.0f, 81.0f, 70.0f, 22.0f }, juce::Justification::centredLeft, 11.8f, Weight::medium, map.s, 8.0f);
            }
        }
        else
        {
            g.setColour (readableOn (cardSurface()));
            drawFit (g, "REDUCTION HISTORY", { 178.0f, 82.0f, 180.0f, 20.0f }, juce::Justification::centredLeft, 10.8f, Weight::semibold, map.s, 8.0f);
        }

        // Deepest reduction readout centered at x=481
        const auto& t = displayedTelemetry();
        const float grVal = bypassed ? 0.0f : std::max (0.0f, t.deepestCutDb);
        g.setColour (contentOn (goldToken(), cardSurface()));
        drawFit (g, "GR  " + juce::String (grVal, 1) + " dB", { 424.0f, 81.0f, 114.0f, 22.0f },
                 juce::Justification::centred, 12.7f, Weight::semibold, map.s, 8.5f, true);

        // Recessed plot container (22, 113, 674, 212, rx=7)
        g.setColour (plotSurface());
        g.fillRoundedRectangle (plotBoxRect, 7.0f);
        g.setColour (hairLine());
        g.drawRoundedRectangle (plotBoxRect, 7.0f, 1.0f);

        if (! monitorOn)
            paintSpectrumPlot (g);
        else
            paintMonitorPlot (g);

        paintBandStrip (g);
    }

    void MrSootherView::paintSpectrumPlot (juce::Graphics& g)
    {
        const double range = static_cast<double> (uiSt.plotRangeDb);
        const juce::Colour fineGrid = plotSurface().interpolatedWith (colour::text, 0.114f);
        const juce::Colour majGrid  = plotSurface().interpolatedWith (colour::text, 0.18f);
        const juce::Colour zeroAxis = plotSurface().interpolatedWith (colour::text, 0.40f);
        const juce::Colour subText  = readableOn (plotSurface());

        // Horizontal dB grid
        std::vector<double> levels;
        if (uiSt.plotRangeDb == 12)
            levels = { 12.0, 9.0, 6.0, 3.0, 0.0, -3.0, -6.0, -9.0, -12.0 };
        else
            levels = { range, range * 0.5, 0.0, -range * 0.5, -range };

        for (const double d : levels)
        {
            const float y = dbToPlotY (d, range);
            const bool isZero = std::fabs (d) < 0.01;
            g.setColour (isZero ? zeroAxis : fineGrid);
            g.drawLine (kPlotX, y, kPlotX + kPlotW, y, isZero ? 1.2f : 1.0f);
            g.setColour (isZero ? colour::text : subText);
            juce::String lbl;
            if (isZero)
                lbl = "0";
            else
            {
                const bool frac = std::fabs (d - std::round (d)) > 0.05;
                lbl = (d > 0.0 ? "+" : minusChar()) + juce::String (std::fabs (d), frac ? 1 : 0);
            }
            drawFit (g, lbl, { 24.0f, y - 7.0f, 25.0f, 14.0f }, juce::Justification::centredRight, 10.2f, Weight::medium, map.s, 7.5f, true);
        }

        // Vertical log frequency grid
        constexpr double allFreqs[] {
            20, 30, 40, 50, 60, 70, 80, 90, 100, 150, 200, 250, 300, 400, 500, 600, 700, 800, 900,
            1000, 1500, 2000, 2500, 3000, 4000, 5000, 6000, 7000, 8000, 9000, 10000, 15000, 20000
        };
        auto isMajorFreq = [] (double f) noexcept
        {
            return f == 20.0 || f == 50.0 || f == 100.0 || f == 200.0 || f == 500.0
                || f == 1000.0 || f == 2000.0 || f == 5000.0 || f == 10000.0 || f == 20000.0;
        };
        for (const double f : allFreqs)
        {
            const float x = freqToPlotX (f);
            const bool maj = isMajorFreq (f);
            g.setColour (maj ? majGrid : fineGrid);
            g.drawLine (x, kPlotY, x, kPlotY + kPlotH, maj ? 0.95f : 0.55f);
            if (maj)
            {
                g.setColour (subText);
                const juce::String lbl = f >= 1000.0 ? (juce::String (juce::roundToInt (f / 1000.0)) + "k")
                                                     : juce::String (juce::roundToInt (f));
                drawFit (g, lbl, { x - 18.0f, 303.0f, 36.0f, 15.0f }, juce::Justification::centred, 10.6f, Weight::medium, map.s, 7.5f, true);
            }
        }

        const auto& in0  = holdActive ? heldIn0  : smoothIn0;
        const auto& in1  = holdActive ? heldIn1  : smoothIn1;
        const auto& cut0 = holdActive ? heldCut0 : smoothCut0;
        const auto& cut1 = holdActive ? heldCut1 : smoothCut1;

        const float lx = freqToPlotX (std::min (param (sd::lowHzIndex), param (sd::highHzIndex)));
        const float hx = freqToPlotX (std::max (param (sd::lowHzIndex), param (sd::highHzIndex)));
        windowLowHandle  = { lx - 8.0f, kPlotY - 4.0f, 16.0f, kPlotH + 8.0f };
        windowHighHandle = { hx - 8.0f, kPlotY - 4.0f, 16.0f, kPlotH + 8.0f };

        {
            juce::Graphics::ScopedSaveState clipState (g);
            g.reduceClipRegion (juce::Rectangle<int> (53, 124, 634, 174));

            // 1. Input spectrum (stronger of L/R or M/S)
            if (showInput)
            {
                juce::Path specLine, specFill;
                for (int i = 0; i < kPts; ++i)
                {
                    const float x = freqToPlotX (sd::pointFrequency (i));
                    const float lv = juce::jlimit (-94.0f, 0.0f, std::max (in0[static_cast<size_t> (i)], in1[static_cast<size_t> (i)]));
                    const float y = (kPlotY + kPlotH) - ((lv + 94.0f) / 94.0f) * (kPlotH + 2.0f);
                    if (i == 0)
                    {
                        specLine.startNewSubPath (x, y);
                        specFill.startNewSubPath (x, kPlotY + kPlotH);
                        specFill.lineTo (x, y);
                    }
                    else
                    {
                        specLine.lineTo (x, y);
                        specFill.lineTo (x, y);
                    }
                }
                specFill.lineTo (kPlotX + kPlotW, kPlotY + kPlotH);
                specFill.closeSubPath();

                juce::ColourGradient sg (aquaToken().withAlpha (0.42f), kPlotX, kPlotY,
                                         blueToken().withAlpha (0.04f), kPlotX, kPlotY + kPlotH, false);
                g.setGradientFill (sg);
                g.fillPath (specFill);
                g.setColour (plotSurface().interpolatedWith (aquaToken(), 0.66f));
                g.strokePath (specLine, juce::PathStrokeType (1.05f));
            }

            const float activeAlpha = bypassed ? 0.27f : 1.0f;

            // 2. Selected band individual contribution (dashed trace in band chip color)
            if (selBand >= 0 && selBand < sd::bandCount && bandOnNow (selBand))
            {
                juce::Path oneLine, oneFill;
                for (size_t i = 0; i < sensCurveFreq.size(); ++i)
                {
                    const float x = freqToPlotX (sensCurveFreq[i]);
                    const float y = dbToPlotY (selBandCurve[i], range);
                    if (i == 0)
                    {
                        oneLine.startNewSubPath (x, y);
                        oneFill.startNewSubPath (x, kPlotZeroY);
                        oneFill.lineTo (x, y);
                    }
                    else
                    {
                        oneLine.lineTo (x, y);
                        oneFill.lineTo (x, y);
                    }
                }
                oneFill.lineTo (kPlotX + kPlotW, kPlotZeroY);
                oneFill.closeSubPath();
                const auto bc = bandTint (selBand);
                g.setColour (bc.withAlpha (0.14f * activeAlpha));
                g.fillPath (oneFill);

                juce::Path dashed;
                const float dash[] { 4.0f, 4.0f };
                juce::PathStrokeType (1.15f).createDashedStroke (dashed, oneLine, dash, 2);
                g.setColour (bc.withAlpha (0.95f * activeAlpha));
                g.fillPath (dashed);
            }

            // 3. Combined detector sensitivity curve (Look accent + subtle vertical glow)
            {
                juce::Path sensLine, sensFill;
                for (size_t i = 0; i < sensCurveFreq.size(); ++i)
                {
                    const float x = freqToPlotX (sensCurveFreq[i]);
                    const float y = dbToPlotY (sensCurve[i], range);
                    if (i == 0)
                    {
                        sensLine.startNewSubPath (x, y);
                        sensFill.startNewSubPath (x, kPlotZeroY);
                        sensFill.lineTo (x, y);
                    }
                    else
                    {
                        sensLine.lineTo (x, y);
                        sensFill.lineTo (x, y);
                    }
                }
                sensFill.lineTo (kPlotX + kPlotW, kPlotZeroY);
                sensFill.closeSubPath();

                juce::ColourGradient glow (purpleToken().withAlpha (0.25f * activeAlpha), kPlotX, kPlotY,
                                           purpleToken().withAlpha (0.02f * activeAlpha), kPlotX, kPlotY + kPlotH, false);
                g.setGradientFill (glow);
                g.fillPath (sensFill);

                g.setColour (colour::accent.withAlpha (activeAlpha));
                g.strokePath (sensLine, juce::PathStrokeType (2.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 4. Actual effective reduction (positive native cut negated downward in amber)
            {
                juce::Path cutLine, cutFill;
                for (int i = 0; i < kPts; ++i)
                {
                    const float x = freqToPlotX (sd::pointFrequency (i));
                    const float c = bypassed ? 0.0f : std::max (0.0f, std::max (cut0[static_cast<size_t> (i)], cut1[static_cast<size_t> (i)]));
                    const float y = dbToPlotY (-static_cast<double> (c), range);
                    if (i == 0)
                    {
                        cutLine.startNewSubPath (x, y);
                        cutFill.startNewSubPath (x, kPlotZeroY);
                        cutFill.lineTo (x, y);
                    }
                    else
                    {
                        cutLine.lineTo (x, y);
                        cutFill.lineTo (x, y);
                    }
                }
                cutFill.lineTo (kPlotX + kPlotW, kPlotZeroY);
                cutFill.closeSubPath();

                juce::ColourGradient cg (goldToken().withAlpha (0.50f * activeAlpha), kPlotX, kPlotZeroY,
                                         goldToken().withAlpha (0.16f * activeAlpha), kPlotX, kPlotY + kPlotH, false);
                g.setGradientFill (cg);
                g.fillPath (cutFill);
                g.setColour (goldToken().withAlpha (activeAlpha));
                g.strokePath (cutLine, juce::PathStrokeType (1.65f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }

            // 5. Shaded zones outside active detector window [lowHz, highHz]
            g.setColour (plotSurface().withAlpha (0.54f));
            if (lx > kPlotX)
                g.fillRect (kPlotX, 124.0f, lx - kPlotX, 175.0f);
            if (hx < kPlotX + kPlotW)
                g.fillRect (hx, 124.0f, (kPlotX + kPlotW) - hx, 175.0f);

            // 6. Draggable detector window dashed edges & top triangle handles
            for (const float bx : { lx, hx })
            {
                const float dash[] { 4.0f, 4.0f };
                g.setColour (colour::textDim.withAlpha (activeAlpha));
                g.drawDashedLine ({ bx, 127.0f, bx, 297.0f }, dash, 2, 1.1f);
                juce::Path tri;
                tri.addTriangle (bx - 5.0f, 126.0f, bx + 5.0f, 126.0f, bx, 133.0f);
                g.fillPath (tri);
            }
        }

        // 7. Numbered band handles (unselected first, selected last on top)
        std::array<int, sd::bandCount> drawOrder {};
        int nNodes = 0;
        for (int b = 0; b < sd::bandCount; ++b)
            if (bandOnNow (b) && b != selBand)
                drawOrder[static_cast<size_t> (nNodes++)] = b;
        if (selBand >= 0 && selBand < sd::bandCount && bandOnNow (selBand))
            drawOrder[static_cast<size_t> (nNodes++)] = selBand;

        for (int k = 0; k < nNodes; ++k)
        {
            const int b = drawOrder[static_cast<size_t> (k)];
            const auto np = nodePosition (b);
            const auto col = bandTint (b);
            const bool isSel = (b == selBand);
            const bool isHot = (b == hoverBand);
            if (isSel)
            {
                g.setColour (col.withAlpha (0.20f));
                g.fillEllipse (np.x - 15.0f, np.y - 15.0f, 30.0f, 30.0f);
                g.setColour (plotSurface());
                g.fillEllipse (np.x - 12.0f, np.y - 12.0f, 24.0f, 24.0f);
                g.setColour (col);
                g.drawEllipse (np.x - 12.0f, np.y - 12.0f, 24.0f, 24.0f, 1.35f);
            }
            else if (isHot)
            {
                g.setColour (col.withAlpha (0.35f));
                g.drawEllipse (np.x - 11.5f, np.y - 11.5f, 23.0f, 23.0f, 1.2f);
            }
            g.setColour (col);
            g.fillEllipse (np.x - 9.0f, np.y - 9.0f, 18.0f, 18.0f);
            g.setColour (plotSurface());
            g.drawEllipse (np.x - 9.0f, np.y - 9.0f, 18.0f, 18.0f, 1.3f);
            g.setColour (textOnColour (col));
            drawFit (g, juce::String (b + 1), { np.x - 9.0f, np.y - 9.0f, 18.0f, 18.0f },
                     juce::Justification::centred, 11.5f, Weight::semibold, map.s, 7.5f);
        }

        // 8. Hover coordinate pill
        if (hoverInPlot && drag == Drag::none && ! bypassed && ! anyModalOverlayOpen() && ! tiltOpen && ! uiSt.presetDrawerOpen)
        {
            const double f = plotXToFreq (hoverPos.x);
            const double sDb = std::max (sd::sensitivityDbAt (*model, f, 0), sd::sensitivityDbAt (*model, f, 1));
            const juce::String tip = formatHzText (f) + " " + dotChar() + " " + formatSignedDb (sDb, 1);
            const float bw = 128.0f, bh = 22.0f;
            const float tx = juce::jlimit (kPlotX + 6.0f, kPlotX + kPlotW - bw - 6.0f, hoverPos.x - bw * 0.5f);
            const float ty = hoverPos.y > 175.0f ? (hoverPos.y - 34.0f) : (hoverPos.y + 16.0f);
            g.setColour (cardSurface().withAlpha (0.94f));
            g.fillRoundedRectangle (tx, ty, bw, bh, 5.0f);
            g.setColour (strongStroke());
            g.drawRoundedRectangle (tx, ty, bw, bh, 5.0f, 1.0f);
            g.setColour (colour::text);
            drawFit (g, tip, { tx + 4.0f, ty, bw - 8.0f, bh }, juce::Justification::centred, 11.0f, Weight::medium, map.s, 8.0f, true);
        }

        // 9. Bypassed badge
        if (bypassed)
        {
            g.setColour (cardSurface());
            g.fillRoundedRectangle (303.0f, 190.0f, 127.0f, 36.0f, 6.0f);
            g.setColour (hairLine());
            g.drawRoundedRectangle (303.0f, 190.0f, 127.0f, 36.0f, 6.0f, 1.0f);
            g.setColour (colour::text);
            drawFit (g, "BYPASSED", { 303.0f, 190.0f, 127.0f, 36.0f }, juce::Justification::centred, 13.0f, Weight::semibold, map.s, 9.0f);
        }
    }

    void MrSootherView::paintMonitorPlot (juce::Graphics& g)
    {
        const auto& t = displayedTelemetry();
        const bool isHighContrast = currentLook().id == "high-contrast";
        const bool useWarmPaper = (! bypassed && ! isHighContrast);
        const float curVuL = holdActive ? heldVuL : vuL;
        const float curVuR = holdActive ? heldVuR : vuR;

        // Dual warm analog VU meters (ch 0 at x=38, ch 1 at x=368, w=311, h=107, y=124)
        for (int ch = 0; ch < 2; ++ch)
        {
            const float x = 38.0f + 330.0f * static_cast<float> (ch);
            const float mid = x + 155.5f;
            const float rms = ch == 0 ? curVuL : curVuR;
            const float pk  = ch == 0 ? t.peakDbL : t.peakDbR;
            const bool clipped = ch == 0 ? t.clipL : t.clipR;

            g.setColour (plotSurface());
            g.fillRoundedRectangle (x, 124.0f, 311.0f, 107.0f, 7.0f);
            g.setColour (hairLine());
            g.drawRoundedRectangle (x, 124.0f, 311.0f, 107.0f, 7.0f, 1.0f);

            const juce::Rectangle<float> face (x + 4.0f, 128.0f, 303.0f, 99.0f);
            juce::Colour inkCol, hotCol, needleCol;
            if (useWarmPaper)
            {
                const juce::Colour creamBase = colour::pianoWhite.brighter (0.90f);
                const juce::Colour warmGold  = colour::warning.brighter (currentLook().dark ? 0.42f : 0.62f);
                const juce::Colour pCenter   = creamBase.interpolatedWith (warmGold, 0.22f);
                const juce::Colour pMid      = creamBase.interpolatedWith (warmGold, 0.36f).darker (0.03f);
                const juce::Colour pEdge     = colour::pianoWhite.interpolatedWith (warmGold, 0.50f).darker (0.14f);

                juce::ColourGradient paper (pCenter, face.getX() + face.getWidth() * 0.48f, face.getY() + face.getHeight() * 0.28f,
                                            pEdge,   face.getX() + face.getWidth() * 1.15f, face.getY() + face.getHeight() * 0.98f, true);
                paper.addColour (0.52, pMid);
                g.setGradientFill (paper);
                g.fillRoundedRectangle (face, 5.0f);
                g.setColour (pEdge.darker (0.20f));
                g.drawRoundedRectangle (face, 5.0f, 1.0f);

                inkCol    = colour::pianoBlack.interpolatedWith (colour::warning, 0.14f);
                hotCol    = colour::danger.darker (0.28f);
                needleCol = colour::danger.darker (0.42f);
            }
            else
            {
                g.setColour (cardSurface());
                g.fillRoundedRectangle (face, 5.0f);
                g.setColour (colour::lineStrong);
                g.drawRoundedRectangle (face, 5.0f, 1.0f);
                inkCol    = colour::text;
                hotCol    = colour::danger;
                needleCol = colour::accent;
            }

            {
                juce::Graphics::ScopedSaveState vuClip (g);
                g.reduceClipRegion (face.toNearestInt());

                const float cy = 269.0f, r = 126.0f;
                auto drawVuArc = [&] (float deg0, float deg1, juce::Colour col, float strokeW)
                {
                    juce::Path arc;
                    arc.addCentredArc (mid, cy, r, r, 0.0f, deg0 * kPi / 180.0f, deg1 * kPi / 180.0f, true);
                    g.setColour (col);
                    g.strokePath (arc, juce::PathStrokeType (strokeW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                };
                drawVuArc (-49.0f, 36.0f, inkCol, 1.25f);
                drawVuArc (36.0f,  49.0f, hotCol, 3.0f);

                for (int j = 0; j <= 23; ++j)
                {
                    const float a = -49.0f + 98.0f * static_cast<float> (j) / 23.0f;
                    const int z = j - 20;
                    const bool major = (j % 5 == 0) || (z == 3);
                    const auto p0 = polarPoint (mid, cy, r, a);
                    const auto p1 = polarPoint (mid, cy, r - (major ? 10.0f : 5.0f), a);
                    g.setColour (z > 0 ? hotCol : inkCol);
                    g.drawLine ({ p0, p1 }, 1.1f);
                    if (j % 5 == 0 || j == 23)
                    {
                        const auto tp = polarPoint (mid, cy, r - 19.0f, a);
                        const juce::String lbl = z > 0 ? "+3" : (z < 0 ? (minusChar() + juce::String (-z)) : "0");
                        drawFit (g, lbl, { tp.x - 14.0f, tp.y - 6.0f, 28.0f, 12.0f }, juce::Justification::centred, 9.8f, Weight::semibold, map.s, 7.0f, true);
                    }
                }

                g.setColour (inkCol);
                drawFit (g, ch == 0 ? "VU  L" : "VU  R", { mid - 45.0f, 184.0f, 90.0f, 16.0f }, juce::Justification::centred, 12.0f, Weight::semibold, map.s, 8.0f);
                drawFit (g, "0 VU = " + minusChar() + "18 dBFS", { mid - 72.0f, 203.0f, 144.0f, 14.0f }, juce::Justification::centred, 9.8f, Weight::medium, map.s, 7.2f);

                // Needle (0 VU = -18 dBFS, full scale -20..+3 VU => -38..-15 dBFS)
                const float norm = juce::jlimit (0.0f, 1.0f, (rms + 38.0f) / 23.0f);
                const float angle = -49.0f + 98.0f * norm;
                const auto tip = polarPoint (mid, cy, r + 5.0f, angle);
                const float baseX = mid + std::tan (angle * kPi / 180.0f) * 43.0f;
                g.setColour (needleCol);
                g.drawLine (baseX, 226.0f, tip.x, tip.y, 1.85f);
            }

            // RMS and Peak readout below meter
            const bool hotPeak = clipped || pk >= 0.0f;
            g.setColour (hotPeak ? colour::danger : colour::text);
            const juce::String rText = "RMS " + formatSignedDb (rms, 1) + "   Peak " + formatSignedDb (pk, 1) + (clipped ? " CLIP" : "");
            drawFit (g, rText, { x, 236.0f, 311.0f, 18.0f }, juce::Justification::centred, 11.4f, Weight::medium, map.s, 8.0f, true);
        }

        // 6-second reduction history (x = 54..686, y = 257..300)
        const juce::Colour majGrid  = plotSurface().interpolatedWith (colour::text, 0.18f);
        const juce::Colour zeroAxis = plotSurface().interpolatedWith (colour::text, 0.40f);
        const juce::Colour subText  = readableOn (plotSurface());
        const double range = static_cast<double> (uiSt.plotRangeDb);

        for (int sIdx = 0; sIdx <= 6; ++sIdx)
        {
            const float gx = kPlotX + kPlotW * static_cast<float> (sIdx) / 6.0f;
            g.setColour (majGrid);
            g.drawLine (gx, 256.0f, gx, 300.0f, 0.9f);
            g.setColour (subText);
            const juce::String lbl = (sIdx == 6) ? "Now" : (minusChar() + juce::String (6 - sIdx) + " s");
            drawFit (g, lbl, { gx - 20.0f, 304.0f, 40.0f, 14.0f }, juce::Justification::centred, 10.4f, Weight::medium, map.s, 7.5f, true);
        }
        g.setColour (zeroAxis);
        g.drawLine (kPlotX, 257.0f, kPlotX + kPlotW, 257.0f, 1.1f);
        g.setColour (subText);
        drawFit (g, "0", { 24.0f, 251.0f, 24.0f, 13.0f }, juce::Justification::centredRight, 9.8f, Weight::medium, map.s, 7.0f, true);
        drawFit (g, minusChar() + juce::String (uiSt.plotRangeDb), { 24.0f, 292.0f, 24.0f, 13.0f }, juce::Justification::centredRight, 9.8f, Weight::medium, map.s, 7.0f, true);

        // Plot 180 points oldest-first left-to-right
        juce::Path histLine, histFill;
        for (int i = 0; i < sd::historyPoints; ++i)
        {
            const float hx = kPlotX + kPlotW * static_cast<float> (i) / static_cast<float> (sd::historyPoints - 1);
            const float val = bypassed ? 0.0f : std::max (0.0f, t.reductionHistoryDb[static_cast<size_t> (i)]);
            const float hy = 257.0f + 43.0f * static_cast<float> (juce::jlimit (0.0, 1.0, static_cast<double> (val) / range));
            if (i == 0)
            {
                histLine.startNewSubPath (hx, hy);
                histFill.startNewSubPath (hx, 257.0f);
                histFill.lineTo (hx, hy);
            }
            else
            {
                histLine.lineTo (hx, hy);
                histFill.lineTo (hx, hy);
            }
        }
        histFill.lineTo (kPlotX + kPlotW, 257.0f);
        histFill.closeSubPath();

        juce::ColourGradient cg (goldToken().withAlpha (0.50f), kPlotX, 257.0f,
                                 goldToken().withAlpha (0.16f), kPlotX, 300.0f, false);
        g.setGradientFill (cg);
        g.fillPath (histFill);
        g.setColour (goldToken());
        g.strokePath (histLine, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    void MrSootherView::paintBandStrip (juce::Graphics& g)
    {
        g.setColour (readableOn (cardSurface()));
        drawFit (g, juce::String (bandsInUse()) + " / 8 active", { 418.0f, 336.0f, 94.0f, 28.0f },
                 juce::Justification::centredLeft, 12.0f, Weight::medium, map.s, 8.5f);

        const bool warnStatus = (audition != sd::AuditionMode::normal)
                             || (param (sd::keyModeIndex) >= 0.5f && keyStatusNow() == sd::KeyStatus::missing);
        g.setColour (warnStatus ? contentOn (goldToken(), cardSurface()) : readableOn (cardSurface()));
        drawFit (g, statusBannerText(), { 516.0f, 336.0f, 172.0f, 28.0f },
                 juce::Justification::centredRight, 12.0f, Weight::semibold, map.s, 8.5f);
    }

    void MrSootherView::paintRoutingCard (juce::Graphics& g)
    {
        g.setColour (cardSurface());
        g.fillRoundedRectangle (716.0f, 69.0f, 232.0f, 307.0f, 10.0f);
        g.setColour (hairLine());
        g.drawRoundedRectangle (716.0f, 69.0f, 232.0f, 307.0f, 10.0f, 1.0f);
        g.drawLine (729.0f, 145.0f, 935.0f, 145.0f, 1.0f);

        // Latency label bottom-left of routing card
        g.setColour (readableOn (cardSurface()));
        drawFit (g, latencyLabelText(), { 729.0f, 350.0f, 140.0f, 19.0f },
                 juce::Justification::centredLeft, 11.4f, Weight::medium, map.s, 8.0f);
    }

    void MrSootherView::paintBandInspectorCard (juce::Graphics& g)
    {
        g.setColour (cardSurface());
        g.fillRoundedRectangle (12.0f, 386.0f, 936.0f, 79.0f, 10.0f);
        g.setColour (hairLine());
        g.drawRoundedRectangle (12.0f, 386.0f, 936.0f, 79.0f, 10.0f, 1.0f);

        const int b = juce::jlimit (0, sd::bandCount - 1, selBand);
        g.setColour (contentOn (bandTint (b), cardSurface()));
        drawFit (g, "BAND " + juce::String (b + 1), { 29.0f, 396.0f, 72.0f, 18.0f },
                 juce::Justification::centredLeft, 11.6f, Weight::semibold, map.s, 8.0f);

        constexpr std::array<const char*, 6> fieldLabels { "Shape", "Frequency", "Sensitivity", "Q", "Slope", "Focus" };
        g.setColour (readableOn (cardSurface()));
        for (size_t j = 0; j < fieldLabels.size(); ++j)
            drawFit (g, fieldLabels[j], { kFieldX[j] + 3.0f, 396.0f, kFieldW[j] - 4.0f, 18.0f },
                     juce::Justification::centredLeft, 11.6f, Weight::semibold, map.s, 8.0f);
    }

    void MrSootherView::paintMainDialsCard (juce::Graphics& g)
    {
        g.setColour (cardSurface());
        g.fillRoundedRectangle (12.0f, 475.0f, 936.0f, 125.0f, 10.0f);
        g.setColour (hairLine());
        g.drawRoundedRectangle (12.0f, 475.0f, 936.0f, 125.0f, 10.0f, 1.0f);
        g.drawLine (727.0f, 488.0f, 727.0f, 586.0f, 1.0f);
    }

    void MrSootherView::paintFooter (juce::Graphics& g)
    {
        g.setColour (hairLine());
        g.drawLine (12.0f, 605.0f, 948.0f, 605.0f, 1.0f);
        g.drawLine (309.0f, 617.0f, 309.0f, 637.0f, 1.0f);

        // Peak pill (656, 613, 144, 28, rx=5)
        const auto& t = displayedTelemetry();
        const float pk = std::max (t.peakDbL, t.peakDbR);
        const bool clip = t.clipL || t.clipR || pk >= 0.0f;
        g.setColour (plotSurface());
        g.fillRoundedRectangle (656.0f, 613.0f, 144.0f, 28.0f, 5.0f);
        g.setColour (clip ? colour::danger : hairLine());
        g.drawRoundedRectangle (656.0f, 613.0f, 144.0f, 28.0f, 5.0f, 1.0f);
        g.setColour (bypassed ? colour::textDim : (clip ? colour::danger : contentOn (aquaToken(), plotSurface())));
        const juce::String pkTxt = bypassed ? "Bypassed" : ("Peak  " + formatSignedDb (pk, 1));
        drawFit (g, pkTxt, { 660.0f, 613.0f, 136.0f, 28.0f }, juce::Justification::centred, 12.0f, Weight::semibold, map.s, 8.5f, true);
    }

    void MrSootherView::paintMachinedDial (juce::Graphics& g, float cx, float cy, float r, int paramIndex, juce::Colour col, bool hovering, bool focused)
    {
        const auto* sp = specAt (paramIndex);
        if (sp == nullptr)
            return;
        const float v = param (paramIndex);
        const float n = static_cast<float> (toNorm (*sp, v));
        const float angle = -139.0f + 278.0f * n;
        const bool bipolar = sp->min < 0.0f && sp->max > 0.0f;
        const float zeroDeg = bipolar ? 0.0f : -139.0f;

        const bool dark = currentLook().dark;
        const juce::Colour dialBase = hovering ? colour::controlHover.brighter (dark ? 0.06f : 0.02f) : colour::controlHover;
        const juce::Colour shade = plotSurface();
        const juce::Colour minorTick = cardSurface().interpolatedWith (colour::text, 0.34f);
        const juce::Colour majorTick = colour::textDim;
        const juce::Colour trackBg   = cardSurface().interpolatedWith (colour::text, 0.24f);

        // 32 perimeter radial ticks
        for (int k = 0; k <= 32; ++k)
        {
            const float d = -139.0f + 278.0f * static_cast<float> (k) / 32.0f;
            const bool major = (k % 4 == 0);
            const auto p0 = polarPoint (cx, cy, r + 3.5f, d);
            const auto p1 = polarPoint (cx, cy, r + (major ? 6.8f : 4.8f), d);
            g.setColour (major ? majorTick : minorTick);
            g.drawLine ({ p0, p1 }, major ? 1.2f : 0.8f);
        }

        // Track arc and active value arc
        {
            juce::Path tr;
            tr.addCentredArc (cx, cy, r, r, 0.0f, -139.0f * kPi / 180.0f, 139.0f * kPi / 180.0f, true);
            g.setColour (trackBg);
            g.strokePath (tr, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        if (std::fabs (angle - zeroDeg) > 0.5f)
        {
            juce::Path va;
            va.addCentredArc (cx, cy, r, r, 0.0f, zeroDeg * kPi / 180.0f, angle * kPi / 180.0f, true);
            g.setColour (col);
            g.strokePath (va, juce::PathStrokeType (3.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Cast shadow + alloy bevel + metallic radial dome + concentric grooves
        {
            const float shR = r * 0.98f;
            juce::ColourGradient shGrad (shade.withAlpha (dark ? 0.90f : 0.28f), cx, cy + 2.5f,
                                         shade.withAlpha (0.0f), cx + shR, cy + 2.5f, true);
            g.setGradientFill (shGrad);
            g.fillEllipse (cx - shR, cy + 2.5f - shR, shR * 2.0f, shR * 2.0f);
        }
        {
            const float outerR = r * 0.90f;
            g.setColour (shade);
            g.fillEllipse (cx - outerR, cy - outerR, outerR * 2.0f, outerR * 2.0f);

            const float alloyR = r * 0.86f;
            juce::ColourGradient alloy (dialBase.interpolatedWith (colour::text, 0.58f), cx, cy - alloyR,
                                        dialBase.interpolatedWith (colour::text, 0.30f), cx, cy + alloyR, false);
            alloy.addColour (0.33, dialBase.interpolatedWith (colour::text, 0.18f));
            alloy.addColour (0.67, shade);
            g.setGradientFill (alloy);
            g.fillEllipse (cx - alloyR, cy - alloyR, alloyR * 2.0f, alloyR * 2.0f);

            const float midR = r * 0.80f;
            g.setColour (dialBase);
            g.fillEllipse (cx - midR, cy - midR, midR * 2.0f, midR * 2.0f);

            const float faceR = r * 0.75f;
            juce::ColourGradient face (dialBase.interpolatedWith (colour::text, dark ? 0.16f : 0.08f), cx - faceR * 0.10f, cy - faceR * 0.44f,
                                       dialBase.interpolatedWith (shade, dark ? 0.45f : 0.22f), cx + faceR * 0.65f, cy + faceR * 0.72f, true);
            face.addColour (0.50, dialBase);
            g.setGradientFill (face);
            g.fillEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f);
            g.setColour (shade);
            g.drawEllipse (cx - faceR, cy - faceR, faceR * 2.0f, faceR * 2.0f, 0.7f);

            const float rimR = r * 0.70f;
            g.setColour (dialBase.interpolatedWith (colour::text, 0.14f));
            g.drawEllipse (cx - rimR, cy - rimR, rimR * 2.0f, rimR * 2.0f, 0.7f);

            g.setColour (dialBase.interpolatedWith (colour::text, 0.13f).withAlpha (0.40f));
            for (int j = 0; j < 4; ++j)
            {
                const float gr = r * (0.25f + 0.088f * static_cast<float> (j));
                g.drawEllipse (cx - gr, cy - gr, gr * 2.0f, gr * 2.0f, 0.35f);
            }
        }

        // Pointer + value-arc endpoint dot
        const auto p0 = polarPoint (cx, cy, r * 0.23f, angle);
        const auto p1 = polarPoint (cx, cy, r * 0.66f, angle);
        g.setColour (shade);
        g.drawLine ({ p0, p1 }, 3.3f);
        g.setColour (colour::text);
        g.drawLine ({ p0, p1 }, 2.3f);

        const auto dotPt = polarPoint (cx, cy, r, angle);
        g.setColour (col);
        g.fillEllipse (dotPt.x - 2.55f, dotPt.y - 2.55f, 5.1f, 5.1f);
        g.setColour (shade);
        g.drawEllipse (dotPt.x - 2.55f, dotPt.y - 2.55f, 5.1f, 5.1f, 0.95f);

        if (focused)
        {
            g.setColour (colour::accent);
            g.drawEllipse (cx - r - 8.5f, cy - r - 8.5f, (r + 8.5f) * 2.0f, (r + 8.5f) * 2.0f, 1.6f);
        }
    }

    void MrSootherView::paintHit (juce::Graphics& g, const Hit& h, int index)
    {
        if (h.kind == Kind::label)
            return;

        // Header hits are drawn cleanly in paintHeader(); only paint subtle hover/focus overlays for them
        const bool isHeaderHit = h.act == Act::prev || h.act == Act::next || h.act == Act::presetMenu
                              || h.act == Act::restore || h.act == Act::slotA || h.act == Act::slotB
                              || h.act == Act::copyAb || h.act == Act::power;
        const bool hovering = (index == hoverHit);
        const bool pressed = (index == pressedHit);
        const bool focused = (index == focusHit && hasKeyboardFocus (false));

        if (isHeaderHit || h.act == Act::toggleInput || h.act == Act::keyMenu || h.act == Act::clipReset)
        {
            if (hovering || focused)
            {
                g.setColour (colour::accent.withAlpha (focused ? 0.9f : 0.45f));
                g.drawRoundedRectangle (h.r.reduced (0.5f), 6.0f, focused ? 1.8f : 1.0f);
            }
            return;
        }

        // Footer transparent-style text/icon buttons
        if (h.act == Act::initPreset || h.act == Act::savePreset || h.act == Act::deletePreset
            || h.act == Act::help || h.act == Act::lookMenu || h.act == Act::undo || h.act == Act::redo || h.act == Act::zoomMenu)
        {
            if (hovering || focused)
            {
                g.setColour (colour::controlHover.withAlpha (0.55f));
                g.fillRoundedRectangle (h.r, 5.0f);
                g.setColour (focused ? colour::accent : strongStroke());
                g.drawRoundedRectangle (h.r.reduced (0.5f), 5.0f, focused ? 1.5f : 1.0f);
            }
            const juce::Colour ink = h.enabled ? colour::text : colour::textFaint;
            const juce::Colour sub = colour::textDim;
            if (h.act == Act::initPreset)
            {
                g.setColour (ink);
                drawFit (g, "Init", h.r, juce::Justification::centred, 12.0f, Weight::semibold, map.s, 8.5f);
            }
            else if (h.act == Act::savePreset)
            {
                drawSvg24 (g, saveIconPath(), { h.r.getX() + 5.0f, h.r.getCentreY() - 7.0f, 14.0f, 14.0f }, sub, 1.8f);
                g.setColour (ink);
                drawFit (g, "Save", h.r.withTrimmedLeft (22.0f), juce::Justification::centredLeft, 12.0f, Weight::semibold, map.s, 8.5f);
            }
            else if (h.act == Act::deletePreset)
            {
                g.setColour (h.enabled ? colour::text : cardSurface().interpolatedWith (colour::text, 0.50f));
                drawFit (g, "Delete", h.r, juce::Justification::centred, 12.0f, Weight::medium, map.s, 8.5f);
            }
            else if (h.act == Act::help)
            {
                drawSvg24 (g, infoCirclePath(), { h.r.getX() + 3.0f, h.r.getCentreY() - 7.5f, 15.0f, 15.0f }, h.on ? colour::accent : sub, 1.8f);
                g.setColour (h.on ? colour::accent : sub);
                drawFit (g, "Help", h.r.withTrimmedLeft (22.0f), juce::Justification::centredLeft, 12.0f, Weight::semibold, map.s, 8.5f);
            }
            else if (h.act == Act::lookMenu)
            {
                tabler::draw (g, tabler::Icon::palette, { h.r.getX() + 4.0f, h.r.getCentreY() - 8.5f, 17.0f, 17.0f }, sub, 1.8f);
                g.setColour (sub);
                drawFit (g, h.text, h.r.withTrimmedLeft (26.0f), juce::Justification::centredLeft, 12.0f, Weight::medium, map.s, 8.5f);
            }
            else if (h.act == Act::undo || h.act == Act::redo)
            {
                drawCurvedUndoArrow (g, h.r.getCentreX(), h.r.getCentreY(), h.act == Act::redo, h.enabled ? colour::textDim : colour::textFaint.withAlpha (0.5f));
            }
            else if (h.act == Act::zoomMenu)
            {
                tabler::draw (g, tabler::Icon::zoomIn, { h.r.getX() + 6.0f, h.r.getCentreY() - 8.5f, 17.0f, 17.0f }, sub, 1.8f);
                g.setColour (colour::text);
                drawFit (g, h.text, { h.r.getX() + 28.0f, h.r.getY(), 46.0f, h.r.getHeight() }, juce::Justification::centredLeft, 12.4f, Weight::semibold, map.s, 8.5f);
                drawSvg24 (g, chevronDownPath(), { h.r.getRight() - 18.0f, h.r.getCentreY() - 7.0f, 14.0f, 14.0f }, sub, 1.8f);
            }
            return;
        }

        // Controls - 80 pill in footer
        if (h.act == Act::allControls && h.r.getY() > 600.0f)
        {
            g.setColour (h.on ? colour::accent : (hovering ? colour::controlHover : colour::control));
            g.fillRoundedRectangle (h.r, 6.0f);
            g.setColour (focused ? colour::accent : strongStroke());
            g.drawRoundedRectangle (h.r.reduced (0.5f), 6.0f, focused ? 1.6f : 1.0f);
            const auto ink = h.on ? textOnColour (colour::accent) : colour::text;
            drawSvg24 (g, listDetailsPath(), { h.r.getX() + 7.0f, h.r.getCentreY() - 7.0f, 14.0f, 14.0f }, h.on ? ink : colour::textDim, 1.8f);
            g.setColour (ink);
            drawFit (g, h.text, h.r.withTrimmedLeft (24.0f).withTrimmedRight (3.0f), juce::Justification::centredLeft, 12.0f, Weight::semibold, map.s, 6.5f);
            return;
        }

        // Shape dropdown in band inspector
        if (h.act == Act::shapeMenu)
        {
            g.setColour (plotSurface());
            g.fillRoundedRectangle (h.r, 5.0f);
            g.setColour (focused ? colour::accent : (hovering ? strongStroke() : hairLine()));
            g.drawRoundedRectangle (h.r.reduced (0.5f), 5.0f, focused ? 1.6f : 1.0f);
            g.setColour (colour::text);
            drawFit (g, h.text, h.r.withTrimmedLeft (9.0f).withTrimmedRight (24.0f), juce::Justification::centredLeft, 12.3f, Weight::semibold, map.s, 8.5f);
            drawSvg24 (g, chevronDownPath(), { h.r.getRight() - 20.0f, h.r.getCentreY() - 7.0f, 14.0f, 14.0f }, colour::textDim, 1.8f);
            return;
        }

        // Recessed numeric readout fields (band inspector, dial readouts, OUT readout)
        if (h.kind == Kind::field)
        {
            const bool isOutReadout = (h.param == sd::outDbIndex);
            if (! isOutReadout)
            {
                g.setColour (plotSurface());
                g.fillRoundedRectangle (h.r, h.r.getHeight() < 24.0f ? 4.0f : 5.0f);
                g.setColour (focused ? colour::accent : (hovering ? strongStroke() : hairLine()));
                g.drawRoundedRectangle (h.r.reduced (0.5f), h.r.getHeight() < 24.0f ? 4.0f : 5.0f, focused ? 1.5f : 1.0f);
            }
            else if (hovering || focused)
            {
                g.setColour (colour::accent.withAlpha (0.55f));
                g.drawRoundedRectangle (h.r.reduced (0.5f), 4.0f, 1.0f);
            }

            juce::Colour ink = colour::text;
            if (isOutReadout)
                ink = readableOn (cardSurface());
            else if (h.dim)
                ink = readableOn (plotSurface());
            else if (h.param == sd::depthIndex || h.param == sd::mixIndex)
                ink = bypassed ? colour::textDim : contentOn (colour::accent, plotSurface());
            else if (h.param == sd::detailIndex)
                ink = bypassed ? colour::textDim : contentOn (aquaToken(), plotSurface());
            else if (h.param == sd::attackMsIndex)
                ink = bypassed ? colour::textDim : contentOn (blueToken(), plotSurface());
            else if (h.param == sd::releaseMsIndex)
                ink = bypassed ? colour::textDim : contentOn (purpleToken(), plotSurface());
            else if (h.param == sd::maxCutDbIndex)
                ink = bypassed ? colour::textDim : contentOn (goldToken(), plotSurface());
            else
                ink = contentOn (bandTint (selBand), plotSurface());

            g.setColour (ink);
            const juce::String txt = isOutReadout
                ? ("OUT  " + formatSignedDb (param (sd::outDbIndex), 1))
                : formatParamValue (h.param, param (h.param));
            drawFit (g, txt, h.r.reduced (4.0f, 0.0f), juce::Justification::centred, 12.6f, Weight::semibold, map.s, 8.5f, true);
            return;
        }

        // Machined rotary dials
        if (h.kind == Kind::dial)
        {
            const float cx = h.r.getCentreX();
            g.setColour (colour::text);
            drawFit (g, h.text, { cx - 48.0f, 480.0f, 96.0f, 18.0f }, juce::Justification::centred, 12.7f, Weight::semibold, map.s, 8.5f);
            const juce::Colour col = accentForKind (h.accentKind);
            paintMachinedDial (g, cx, kDialY, kDialR, h.param, col, hovering || pressed, focused);
            return;
        }

        // Horizontal sliders (Link, Focus, and Tilt overlay sliders)
        if (h.kind == Kind::slider)
        {
            const auto* sp = specAt (h.param);
            if (sp == nullptr)
                return;
            const float v = param (h.param);
            const float n = static_cast<float> (toNorm (*sp, v));
            const bool centred = sp->min < 0.0f && sp->max > 0.0f;
            const auto bg = h.overlay ? colour::raised : cardSurface();
            g.setColour (h.dim ? colour::textDim : colour::text);
            drawFit (g, h.text, { h.r.getX(), h.r.getY(), h.r.getWidth() * 0.56f, 16.0f }, juce::Justification::centredLeft, 12.0f, Weight::medium, map.s, 8.5f);
            g.setColour (h.dim ? colour::textDim : contentOn (aquaToken(), bg));
            drawFit (g, formatParamValue (h.param, v), { h.r.getX() + h.r.getWidth() * 0.50f, h.r.getY(), h.r.getWidth() * 0.50f, 16.0f },
                     juce::Justification::centredRight, 11.8f, Weight::semibold, map.s, 8.5f, true);

            const float ty = h.r.getY() + 22.0f;
            const float tx0 = h.r.getX() + 2.0f;
            const float tw = std::max (8.0f, h.r.getWidth() - 4.0f);
            g.setColour (colour::lineStrong);
            g.fillRoundedRectangle (tx0, ty - 2.0f, tw, 4.0f, 2.0f);
            const float vx = tx0 + n * tw;
            const float fromX = centred ? (tx0 + static_cast<float> (toNorm (*sp, 0.0)) * tw) : tx0;
            g.setColour (h.dim ? colour::textDim : aquaToken());
            g.fillRoundedRectangle (std::min (fromX, vx), ty - 2.0f, std::fabs (vx - fromX), 4.0f, 2.0f);
            g.setColour (colour::text);
            g.fillEllipse (vx - 5.0f, ty - 5.0f, 10.0f, 10.0f);
            g.setColour (plotSurface());
            g.drawEllipse (vx - 5.0f, ty - 5.0f, 10.0f, 10.0f, 1.0f);
            if (focused)
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (h.r.reduced (0.5f), 4.0f, 1.4f);
            }
            return;
        }

        // Standard chips and segmented buttons
        const juce::Colour onCol = accentForKind (h.accentKind, h.act == Act::bandSelect || h.act == Act::bandOn ? h.arg : -1);
        juce::Colour fill = pressed ? colour::controlDown : (hovering && h.enabled ? colour::controlHover : colour::control);
        juce::Colour stroke = hairLine();
        juce::Colour ink = h.enabled ? colour::text : colour::textFaint;

        if (h.act == Act::presetRow)
        {
            fill = h.on ? colour::accentSoft : (hovering ? colour::controlHover : cardSurface());
            stroke = h.on ? colour::accent : hairLine();
            ink = colour::text;
        }
        else if (h.act == Act::presetStar)
        {
            fill = juce::Colour();
            stroke = juce::Colour();
            ink = h.on ? goldToken() : colour::textDim;
        }
        else if (h.on)
        {
            fill = onCol;
            stroke = onCol;
            ink = textOnColour (onCol);
        }
        else if (! h.enabled)
        {
            fill = colour::control.withAlpha (0.55f);
            ink = colour::textFaint;
        }

        const float rad = (h.act == Act::presetRow || h.act == Act::presetStar) ? 5.0f : 6.0f;
        if (fill.getAlpha() > 0)
        {
            g.setColour (fill);
            g.fillRoundedRectangle (h.r, rad);
        }
        if (stroke.getAlpha() > 0)
        {
            g.setColour (focused ? colour::accent : stroke);
            g.drawRoundedRectangle (h.r.reduced (0.5f), rad, focused ? 1.6f : 1.0f);
        }

        if (h.act == Act::bandSelect && ! h.on && ! h.dim)
        {
            g.setColour (bandTint (h.arg));
            g.fillRoundedRectangle (h.r.getX() + 6.0f, h.r.getBottom() - 4.0f, h.r.getWidth() - 12.0f, 2.0f, 1.0f);
        }
        if (h.act == Act::presetRow)
        {
            g.setColour (ink);
            drawFit (g, h.text, h.r.reduced (8.0f, 0.0f), juce::Justification::centredLeft, 12.0f, h.on ? Weight::semibold : Weight::regular, map.s, 8.5f);
            return;
        }

        g.setColour (ink);
        const float px = (h.r.getHeight() <= 21.0f) ? 10.9f : (h.r.getHeight() <= 26.0f ? 11.7f : 12.0f);
        drawFit (g, h.text, h.r.reduced (2.0f, 0.0f), juce::Justification::centred, px, Weight::semibold, map.s, 6.5f);
    }

    void MrSootherView::paintPresetOverlay (juce::Graphics& g)
    {
        const auto pr = presetOverlayRect;
        g.setColour (colour::canvas.withAlpha (0.45f));
        g.fillRoundedRectangle (1.0f, 58.0f, 958.0f, 587.0f, 10.0f);

        g.setColour (colour::raised);
        g.fillRoundedRectangle (pr, 10.0f);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (pr.reduced (0.5f), 10.0f, 1.2f);

        g.setColour (colour::text);
        drawFit (g, "Presets " + dotChar() + " 44 factory", { pr.getX() + 14.0f, pr.getY() + 10.0f, 200.0f, 22.0f },
                 juce::Justification::centredLeft, 13.5f, Weight::semibold, map.s, 9.0f);
        const auto vis = visiblePresets();
        g.setColour (readableOn (colour::raised));
        drawFit (g, juce::String (static_cast<int> (vis.size())) + " shown", { pr.getRight() - 144.0f, pr.getY() + 10.0f, 70.0f, 22.0f },
                 juce::Justification::centredRight, 11.0f, Weight::medium, map.s, 8.5f);

        if (vis.empty())
        {
            g.setColour (readableOn (colour::raised));
            drawFit (g, "No matching presets", { pr.getX() + 14.0f, pr.getCentreY() - 12.0f, pr.getWidth() - 28.0f, 24.0f },
                     juce::Justification::centred, 12.0f, Weight::regular, map.s, 8.5f);
        }
    }

    void MrSootherView::paintTiltOverlay (juce::Graphics& g)
    {
        g.setColour (colour::canvas.withAlpha (0.55f));
        g.fillRoundedRectangle (1.0f, 58.0f, 958.0f, 587.0f, 10.0f);

        g.setColour (colour::raised);
        g.fillRoundedRectangle (tiltRect, 10.0f);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (tiltRect.reduced (0.5f), 10.0f, 1.2f);
        g.setColour (colour::text);
        drawFit (g, "Tilt, range & gain", { tiltRect.getX() + 16.0f, tiltRect.getY() + 10.0f, 240.0f, 24.0f },
                 juce::Justification::centredLeft, 14.0f, Weight::semibold, map.s, 9.0f);
        g.setColour (readableOn (colour::raised));
        drawFit (g, "Tilts blend smoothly in log frequency from 500 Hz to 2 kHz.",
                 { tiltRect.getX() + 210.0f, tiltRect.getY() + 12.0f, tiltRect.getWidth() - 304.0f, 20.0f },
                 juce::Justification::centredLeft, 10.8f, Weight::regular, map.s, 8.0f);
    }

    // =========================================================================================
    // Actions
    void MrSootherView::doAction (const Hit& h)
    {
        if (! h.enabled && ! (h.kind == Kind::seg && h.param >= 0))
        {
            if (h.act == Act::auditKey)
                studio.setMessage ("Mr. Soother: choose External and pick a key track first.");
            return;
        }
        if (h.kind == Kind::seg && h.param >= 0)
        {
            if (! h.enabled)
            {
                studio.setMessage ("Mr. Soother: Quality and Phase are held at Normal and Minimum while Low Latency is on.");
                return;
            }
            if (h.param == sd::keyModeIndex)
            {
                if (h.arg == 0 && audition == sd::AuditionMode::keyListen)
                    setAudition (sd::AuditionMode::normal);
                setChoice (h.param, static_cast<float> (h.arg));
                return;
            }
            setChoice (h.param, static_cast<float> (h.arg));
            return;
        }

        switch (h.act)
        {
            case Act::prev: stepPreset (-1); break;
            case Act::next: stepPreset (1); break;
            case Act::presetMenu: setPresetStudioOpen (! uiSt.presetDrawerOpen); break;
            case Act::presetClose: setPresetStudioOpen (false); break;
            case Act::restore: restorePreset(); break;
            case Act::slotA: switchAbSlot (0); break;
            case Act::slotB: switchAbSlot (1); break;
            case Act::copyAb: copyAbSlot(); break;
            case Act::power: togglePower(); break;
            case Act::viewDesk: setMonitorView (false); break;
            case Act::viewMonitor: setMonitorView (true); break;
            case Act::toggleInput: setShowInput (! showInput); break;
            case Act::hold: setHold (! holdActive); break;
            case Act::rangeMenu: showRangeMenu(); break;
            case Act::auditNormal: setAudition (sd::AuditionMode::normal); break;
            case Act::auditDelta: setAudition (audition == sd::AuditionMode::delta ? sd::AuditionMode::normal : sd::AuditionMode::delta); break;
            case Act::auditKey:   setAudition (audition == sd::AuditionMode::keyListen ? sd::AuditionMode::normal : sd::AuditionMode::keyListen); break;
            case Act::auditBand:  setAudition (audition == sd::AuditionMode::bandListen ? sd::AuditionMode::normal : sd::AuditionMode::bandListen); break;
            case Act::qualityLock: setQualityLock (! uiSt.qualityLock); break;
            case Act::latencyLock: setLowLatencyLock (! uiSt.lowLatencyLock); break;
            case Act::lowLatencyToggle:
            {
                const bool turningOn = param (sd::lowLatencyIndex) < 0.5f;
                if (turningOn)
                {
                    uiSt.savedQuality = juce::jlimit (0, 2, juce::roundToInt (param (sd::qualityIndex)));
                    uiSt.savedPhase   = juce::jlimit (0, 1, juce::roundToInt (param (sd::phaseIndex)));
                    storeUiState();
                    setChoice (sd::lowLatencyIndex, 1.0f);
                }
                else
                {
                    // Disabling tracking restores the saved Quality and Phase choices.
                    studio.checkpoint();
                    gesture (sd::lowLatencyIndex, true);
                    gesture (sd::qualityIndex, true);
                    gesture (sd::phaseIndex, true);
                    setParams ({ { sd::lowLatencyIndex, 0.0f },
                                 { sd::qualityIndex, static_cast<float> (juce::jlimit (0, 2, uiSt.savedQuality)) },
                                 { sd::phaseIndex,   static_cast<float> (juce::jlimit (0, 1, uiSt.savedPhase)) } }, false);
                    gesture (sd::lowLatencyIndex, false);
                    gesture (sd::qualityIndex, false);
                    gesture (sd::phaseIndex, false);
                }
                break;
            }
            case Act::keyMenu: showSidechainMenu(); break;
            case Act::clipReset: clearClip(); break;
            case Act::bandSelect: selectBand (h.arg); break;
            case Act::addBand:
            {
                const double lo = std::min (param (sd::lowHzIndex), param (sd::highHzIndex));
                const double hi = std::max (param (sd::lowHzIndex), param (sd::highHzIndex));
                constexpr double cands[] { 1000.0, 5000.0, 650.0, 12000.0, 3000.0, 125.0, 8000.0, 350.0, 1500.0 };
                double chosenFreq = std::sqrt (lo * hi);
                for (const double f : cands)
                {
                    if (f < lo || f > hi)
                        continue;
                    const float fx = freqToPlotX (f);
                    bool clear = true;
                    for (int b = 0; b < sd::bandCount; ++b)
                        if (bandOnNow (b) && std::fabs (freqToPlotX (bandValue (b, sd::bFreq)) - fx) < 28.0f)
                            clear = false;
                    if (clear)
                    {
                        chosenFreq = f;
                        break;
                    }
                }
                (void) addBandAt (chosenFreq, 3.0);
                break;
            }
            case Act::bandOn:
            {
                const int b = juce::jlimit (0, sd::bandCount - 1, selBand);
                const bool isOn = bandOnNow (b);
                studio.checkpoint();
                setParam (sd::bandParam (b, sd::bEnabled), isOn ? 0.0f : 1.0f, false);
                if (isOn && audition == sd::AuditionMode::bandListen)
                    setAudition (sd::AuditionMode::normal);
                relayout();
                break;
            }
            case Act::shapeMenu: showShapeMenu(); break;
            case Act::removeBand: removeBand (selBand); break;
            case Act::tilt: setTiltDrawerOpen (! tiltOpen); break;
            case Act::allControls: setControlsDrawerOpen (! isControlsDrawerOpen()); break;
            case Act::initPreset: initDefaults(); break;
            case Act::savePreset: openSavePrompt (false); break;
            case Act::deletePreset: deleteSelectedUserPreset(); break;
            case Act::help: setHelpOpen (! isHelpOpen()); break;
            case Act::lookMenu: showLookMenu(); break;
            case Act::undo: studio.undo(); break;
            case Act::redo: studio.redo(); break;
            case Act::zoomMenu: showScaleMenu(); break;
            case Act::presetRow: applyPreset (h.arg, true); break;
            case Act::presetStar:
                if (h.arg >= 0 && static_cast<size_t> (h.arg) < presetEntries.size())
                    toggleFavourite (presetEntries[static_cast<size_t> (h.arg)].id);
                break;
            case Act::category: categoryIndex = h.arg; presetScroll = 0; relayout(); break;
            case Act::presetSave: openSavePrompt (false); break;
            case Act::presetRename: openSavePrompt (true); break;
            case Act::presetDelete: deleteSelectedUserPreset(); break;
            case Act::presetDefault: setDefaultPreset(); break;
            case Act::presetRestore: restorePreset(); break;
            case Act::presetCommit: commitPreview(); break;
            case Act::presetCancel: cancelPreview(); relayout(); break;
            case Act::none: break;
        }
    }

    // =========================================================================================
    // Mouse & Keyboard
    void MrSootherView::mouseMove (const juce::MouseEvent& e)
    {
        if (anyModalOverlayOpen())
            return;
        const auto p = toDesign (e.position);
        const int idx = hitIndexAt (p);
        const bool blockedOverlay = (tiltOpen && tiltRect.contains (p)) || (uiSt.presetDrawerOpen && presetOverlayRect.contains (p));
        const bool inDeskPlot = (uiSt.viewMode == 0) && plotGridRect.contains (p) && ! blockedOverlay;
        const int node = inDeskPlot ? hitNode (p) : -1;
        if (idx != hoverHit || node != hoverBand || inDeskPlot != hoverInPlot || inDeskPlot)
        {
            hoverHit = idx;
            hoverBand = node;
            hoverInPlot = inDeskPlot;
            hoverPos = p;
            repaint();
        }
        if (inDeskPlot)
        {
            const bool onEdge = windowLowHandle.contains (p) || windowHighHandle.contains (p);
            setMouseCursor (onEdge ? juce::MouseCursor::LeftRightResizeCursor
                                   : (node >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::CrosshairCursor));
        }
        else if (idx >= 0)
        {
            const auto kind = hits[static_cast<size_t> (idx)].kind;
            setMouseCursor (kind == Kind::dial ? juce::MouseCursor::UpDownResizeCursor
                                               : (kind == Kind::slider ? juce::MouseCursor::LeftRightResizeCursor
                                                                       : juce::MouseCursor::PointingHandCursor));
        }
        else
            setMouseCursor (juce::MouseCursor::NormalCursor);
    }

    void MrSootherView::mouseExit (const juce::MouseEvent&)
    {
        hoverHit = -1;
        hoverBand = -1;
        hoverInPlot = false;
        repaint();
    }

    void MrSootherView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        if (entry != nullptr)
        {
            dismissTextEntry (true);
            return;
        }
        if (anyModalOverlayOpen())
            return;
        const auto p = toDesign (e.position);
        dragStart = p;

        if (tiltOpen && ! tiltRect.contains (p))
        {
            setTiltDrawerOpen (false);
            return;
        }
        if (uiSt.presetDrawerOpen && ! presetOverlayRect.contains (p))
        {
            setPresetStudioOpen (false);
            return;
        }

        const int idx = hitIndexAt (p);
        if (idx >= 0)
        {
            const auto h = hits[static_cast<size_t> (idx)];
            focusHit = idx;

            // Right-clicking External button opens the host sidechain key selector directly
            if (h.kind == Kind::seg && h.param == sd::keyModeIndex && h.arg == 1 && e.mods.isPopupMenu())
            {
                showSidechainMenu();
                return;
            }
            if (h.kind == Kind::field)
            {
                if (e.mods.isPopupMenu())
                {
                    beginTextEntry (h);
                    return;
                }
                const auto* sp = specAt (h.param);
                if (sp == nullptr)
                    return;
                drag = Drag::control;
                dragHit = idx;
                dragParam = h.param;
                pressedHit = idx;
                dragStartVal = param (h.param);
                dragStartNorm = static_cast<float> (toNorm (*sp, dragStartVal));
                beginGesture (h.param, true);
                dragGesture = true;
                repaint();
                return;
            }
            if (h.kind == Kind::dial || h.kind == Kind::slider)
            {
                if (e.mods.isPopupMenu())
                {
                    beginTextEntry (h);
                    return;
                }
                const auto* sp = specAt (h.param);
                if (sp == nullptr)
                    return;
                drag = Drag::control;
                dragHit = idx;
                dragParam = h.param;
                pressedHit = idx;
                dragStartVal = param (h.param);
                dragStartNorm = static_cast<float> (toNorm (*sp, dragStartVal));
                beginGesture (h.param, true);
                dragGesture = true;
                if (h.kind == Kind::slider && ! e.mods.isShiftDown())
                {
                    const float n = juce::jlimit (0.0f, 1.0f, (p.x - h.r.getX() - 2.0f) / std::max (1.0f, h.r.getWidth() - 4.0f));
                    dragStartNorm = n;
                    applyDragValue (h.param, n);
                }
                repaint();
                return;
            }
            if (e.mods.isPopupMenu())
                return;
            pressedHit = idx;
            doAction (h);
            pressedHit = -1;
            repaint();
            return;
        }

        if (uiSt.viewMode != 0 || ! plotBoxRect.contains (p))
            return;

        // Band nodes take priority over window edges when overlapping
        const int node = hitNode (p);
        if (node >= 0)
        {
            selectBand (node);
            drag = Drag::node;
            dragBand = node;
            dragStartFreqNorm = static_cast<float> (std::log10 (std::max (20.0, static_cast<double> (bandValue (node, sd::bFreq))) / 20.0) / 3.0);
            dragStartSens = bandValue (node, sd::bSens);
            dragStartBandFreq = bandValue (node, sd::bFreq);
            dragStartBandSens = bandValue (node, sd::bSens);
            studio.checkpoint();
            gesture (sd::bandParam (node, sd::bFreq), true);
            gesture (sd::bandParam (node, sd::bSens), true);
            dragGesture = true;
            repaint();
            return;
        }

        if (windowLowHandle.contains (p) || windowHighHandle.contains (p))
        {
            const bool low = std::fabs (p.x - windowLowHandle.getCentreX()) <= std::fabs (p.x - windowHighHandle.getCentreX());
            drag = low ? Drag::windowLow : Drag::windowHigh;
            const int pi = low ? sd::lowHzIndex : sd::highHzIndex;
            dragStartVal = param (pi);
            beginGesture (pi, true);
            dragGesture = true;
            return;
        }
    }

    void MrSootherView::mouseDrag (const juce::MouseEvent& e)
    {
        if (drag == Drag::none)
            return;
        const auto p = toDesign (e.position);
        const float fine = e.mods.isShiftDown() ? 0.18f : 1.0f;

        if (drag == Drag::control && dragHit >= 0 && static_cast<size_t> (dragHit) < hits.size())
        {
            const auto h = hits[static_cast<size_t> (dragHit)];
            float n = dragStartNorm;
            if (h.kind == Kind::dial || h.kind == Kind::field)
                n = dragStartNorm + (dragStart.y - p.y) / 160.0f * fine;
            else if (e.mods.isShiftDown())
                n = dragStartNorm + (p.x - dragStart.x) / std::max (1.0f, h.r.getWidth() - 4.0f) * 0.18f;
            else
                n = (p.x - h.r.getX() - 2.0f) / std::max (1.0f, h.r.getWidth() - 4.0f);
            applyDragValue (h.param, juce::jlimit (0.0f, 1.0f, n));
            repaint();
            return;
        }

        if (drag == Drag::windowLow || drag == Drag::windowHigh)
        {
            const double f = juce::jlimit (20.0, 20000.0, plotXToFreq (p.x));
            setParam (drag == Drag::windowLow ? sd::lowHzIndex : sd::highHzIndex, static_cast<float> (std::round (f)), false);
            repaint();
            return;
        }

        if (drag == Drag::node && dragBand >= 0)
        {
            const float nx = dragStartFreqNorm + (p.x - dragStart.x) / kPlotW * fine;
            const double f = 20.0 * std::pow (1000.0, juce::jlimit (0.0f, 1.0f, nx));
            const double dsens = (plotYToDb (p.y, uiSt.plotRangeDb) - plotYToDb (dragStart.y, uiSt.plotRangeDb)) * fine;
            const int shape = juce::roundToInt (bandValue (dragBand, sd::bShape));
            std::vector<std::pair<int, float>> ch { { sd::bandParam (dragBand, sd::bFreq), static_cast<float> (std::round (f)) } };
            if (shapeUsesSens (shape))
            {
                const double s = std::round (juce::jlimit (-12.0, 12.0, static_cast<double> (dragStartSens) + dsens) * 10.0) / 10.0;
                ch.push_back ({ sd::bandParam (dragBand, sd::bSens), static_cast<float> (s) });
            }
            setParams (ch, false);
            hoverPos = p;
            repaint();
        }
    }

    void MrSootherView::mouseUp (const juce::MouseEvent& e)
    {
        // A clean click (without dragging) on a recessed numeric field opens exact text entry.
        const bool wasFieldClick = (drag == Drag::control && dragHit >= 0 && static_cast<size_t> (dragHit) < hits.size()
                                    && hits[static_cast<size_t> (dragHit)].kind == Kind::field
                                    && dragStart.getDistanceFrom (toDesign (e.position)) < 3.0f);
        const Hit clickedField = wasFieldClick ? hits[static_cast<size_t> (dragHit)] : Hit {};
        endActiveDrag (false);
        if (wasFieldClick)
            beginTextEntry (clickedField);
        repaint();
    }

    void MrSootherView::mouseDoubleClick (const juce::MouseEvent& e)
    {
        if (anyModalOverlayOpen())
            return;
        const auto p = toDesign (e.position);
        const int idx = hitIndexAt (p);
        if (idx >= 0)
        {
            const auto h = hits[static_cast<size_t> (idx)];
            if (h.kind == Kind::dial || h.kind == Kind::slider)
            {
                if (const auto* sp = specAt (h.param))
                {
                    beginGesture (h.param, true);
                    setParam (h.param, sp->defaultValue, false);
                    beginGesture (h.param, false);
                }
            }
            return;
        }
        if (uiSt.viewMode != 0 || ! plotGridRect.contains (p))
            return;
        const int node = hitNode (p);
        if (node >= 0)
        {
            resetBand (node);
            return;
        }
        if (! windowLowHandle.contains (p) && ! windowHighHandle.contains (p))
            (void) addBandAt (plotXToFreq (p.x), plotYToDb (p.y, uiSt.plotRangeDb));
    }

    void MrSootherView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (anyModalOverlayOpen())
            return;
        const auto p = toDesign (e.position);
        const float d = std::fabs (w.deltaY) > 0.0f ? w.deltaY : w.deltaX;
        if (std::fabs (d) < 1.0e-5f)
            return;
        if (uiSt.presetDrawerOpen && presetOverlayRect.contains (p))
        {
            presetScroll -= d > 0.0f ? 1 : (d < 0.0f ? -1 : 0);
            relayout();
            return;
        }
        const int idx = hitIndexAt (p);
        if (idx >= 0)
        {
            const auto h = hits[static_cast<size_t> (idx)];
            if (h.kind == Kind::dial || h.kind == Kind::slider || h.kind == Kind::field)
            {
                if (const auto* sp = specAt (h.param))
                {
                    const float step = (e.mods.isShiftDown() ? 0.004f : 0.025f) * (d > 0.0f ? 1.0f : -1.0f);
                    beginGesture (h.param, true);
                    applyDragValue (h.param, juce::jlimit (0.0f, 1.0f, static_cast<float> (toNorm (*sp, param (h.param))) + step));
                    beginGesture (h.param, false);
                    return;
                }
            }
        }
        if (uiSt.viewMode == 0 && plotGridRect.contains (p))
        {
            const int node = hitNode (p);
            const int band = node >= 0 ? node : selBand;
            if (band >= 0 && band < sd::bandCount && bandOnNow (band))
            {
                const double q = bandValue (band, sd::bQ) * std::pow (e.mods.isShiftDown() ? 1.02 : 1.08, d > 0.0f ? 1.0 : -1.0);
                beginGesture (sd::bandParam (band, sd::bQ), true);
                setParam (sd::bandParam (band, sd::bQ), static_cast<float> (juce::jlimit (0.3, 12.0, std::round (q * 100.0) / 100.0)), false);
                beginGesture (sd::bandParam (band, sd::bQ), false);
            }
        }
    }

    bool MrSootherView::keyPressed (const juce::KeyPress& k)
    {
        const auto mods = k.getModifiers();
        const auto c = k.getTextCharacter();

        if (k == juce::KeyPress::escapeKey)
        {
            if (drag != Drag::none) { endActiveDrag (true); repaint(); return true; }
            if (entry != nullptr) { dismissTextEntry (false); return true; }
            if (savePrompt != nullptr) { closeSavePrompt(); return true; }
            if (isControlsDrawerOpen()) { setControlsDrawerOpen (false); return true; }
            if (isHelpOpen()) { setHelpOpen (false); return true; }
            if (tiltOpen) { setTiltDrawerOpen (false); return true; }
            if (uiSt.presetDrawerOpen) { setPresetStudioOpen (false); return true; }
            if (previewing) { cancelPreview(); relayout(); return true; }
            if (audition != sd::AuditionMode::normal) { setAudition (sd::AuditionMode::normal); return true; }
            focusHit = -1;
            repaint();
            return true;
        }

        if (mods.isCommandDown() || mods.isCtrlDown())
        {
            if (c == 'z' || c == 'Z')
            {
                if (mods.isShiftDown()) studio.redo();
                else studio.undo();
                return true;
            }
            if (c == '+' || c == '=' || k.getKeyCode() == juce::KeyPress::numberPadAdd)
            {
                if (onScaleRequested) onScaleRequested (clampScale (currentScale() + 0.25f));
                return true;
            }
            if (c == '-' || k.getKeyCode() == juce::KeyPress::numberPadSubtract)
            {
                if (onScaleRequested) onScaleRequested (clampScale (currentScale() - 0.25f));
                return true;
            }
            if (c == '0' || k.getKeyCode() == juce::KeyPress::numberPad0)
            {
                if (onScaleRequested) onScaleRequested (defaultScale);
                return true;
            }
        }

        if (k == juce::KeyPress::tabKey)
        {
            const int n = static_cast<int> (hits.size());
            if (n == 0)
                return false;
            int next = focusHit;
            for (int i = 0; i < n; ++i)
            {
                next = ((next + (mods.isShiftDown() ? -1 : 1)) % n + n) % n;
                const auto& h = hits[static_cast<size_t> (next)];
                const bool overlayOpen = tiltOpen || uiSt.presetDrawerOpen;
                if (h.kind != Kind::label && (! overlayOpen || h.overlay) && h.enabled)
                    break;
            }
            focusHit = next;
            repaint();
            return true;
        }

        if (focusHit >= 0 && static_cast<size_t> (focusHit) < hits.size())
        {
            const auto h = hits[static_cast<size_t> (focusHit)];
            const bool isNumeric = h.kind == Kind::dial || h.kind == Kind::slider || h.kind == Kind::field;
            if (isNumeric && (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey || k == juce::KeyPress::downKey))
            {
                if (const auto* sp = specAt (h.param))
                {
                    const float dir = (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey) ? 1.0f : -1.0f;
                    const float step = (mods.isShiftDown() ? 0.004f : 0.025f) * dir;
                    beginGesture (h.param, true);
                    applyDragValue (h.param, juce::jlimit (0.0f, 1.0f, static_cast<float> (toNorm (*sp, param (h.param))) + step));
                    beginGesture (h.param, false);
                    return true;
                }
            }
            if (isNumeric && k == juce::KeyPress::homeKey)
            {
                if (const auto* sp = specAt (h.param))
                {
                    beginGesture (h.param, true);
                    setParam (h.param, sp->defaultValue, false);
                    beginGesture (h.param, false);
                    return true;
                }
            }
            if ((h.kind == Kind::chip || h.kind == Kind::seg) && (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey))
            {
                doAction (h);
                return true;
            }
            if (isNumeric && k == juce::KeyPress::returnKey)
            {
                beginTextEntry (h);
                return true;
            }
        }

        if (selBand >= 0 && selBand < sd::bandCount && bandOnNow (selBand))
        {
            const double octStep = mods.isShiftDown() ? (1.0 / 96.0) : (1.0 / 24.0);
            const double sensStep = mods.isShiftDown() ? 0.1 : 0.5;
            if (k == juce::KeyPress::leftKey)  { nudgeBand (selBand, -octStep, 0.0); return true; }
            if (k == juce::KeyPress::rightKey) { nudgeBand (selBand,  octStep, 0.0); return true; }
            if (k == juce::KeyPress::upKey)    { nudgeBand (selBand, 0.0,  sensStep); return true; }
            if (k == juce::KeyPress::downKey)  { nudgeBand (selBand, 0.0, -sensStep); return true; }
            if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
            {
                removeBand (selBand);
                return true;
            }
        }

        return false;
    }

    juce::String MrSootherView::getTooltip()
    {
        if (hoverHit >= 0 && static_cast<size_t> (hoverHit) < hits.size())
            return hits[static_cast<size_t> (hoverHit)].tip;
        if (hoverBand >= 0)
            return "Band " + juce::String (hoverBand + 1) + ": drag to move, wheel for Q, double-click to reset, Delete to remove (Shift = fine)";
        if (hoverInPlot && (windowLowHandle.contains (hoverPos) || windowHighHandle.contains (hoverPos)))
            return "Detector window edge: drag horizontally to restrict detection range (program spectrum stays untouched)";
        return {};
    }

    // =========================================================================================
    // Model curve evaluation & telemetry refresh
    void MrSootherView::syncModel()
    {
        if (model == nullptr)
            return;
        if (curveDirty)
        {
            curveDirty = false;
            for (size_t i = 0; i < values.size(); ++i)
                model->setParam (static_cast<int> (i), values[i]);
            const int activeBand = juce::jlimit (0, sd::bandCount - 1, selBand);
            for (size_t i = 0; i < sensCurveFreq.size(); ++i)
            {
                const double f = sensCurveFreq[i];
                sensCurve[i] = std::max (sd::sensitivityDbAt (*model, f, 0), sd::sensitivityDbAt (*model, f, 1));
                selBandCurve[i] = sd::bandSensitivityDbAt (*model, activeBand, f);
            }
        }

        if (! previewActive)
            return;

        // Deterministic illustrative telemetry ONLY when previewActive is explicitly requested by screenshots/tests
        const bool missing = keyStatusNow() == sd::KeyStatus::missing || keyStatusNow() == sd::KeyStatus::connectedSilent;
        const double lo = std::min (param (sd::lowHzIndex), param (sd::highHzIndex));
        const double hi = std::max (param (sd::lowHzIndex), param (sd::highHzIndex));
        const double cap = param (sd::maxCutDbIndex) > 0.0f ? static_cast<double> (param (sd::maxCutDbIndex)) : 12.0;
        const double depthScale = static_cast<double> (param (sd::depthIndex)) / 50.0;

        for (int k = 0; k < kPts; ++k)
        {
            const double f = sd::pointFrequency (k);
            const double lf = std::log10 (f / 20.0) / 3.0;
            // Realistic vocal/mix spectral tilt (warm lows, gentle high rolloff) + localized narrow resonances
            double in0 = -20.0 - 24.0 * lf
                       + 5.5 * std::exp (-0.5 * std::pow (std::log2 (f / 65.0) / 0.8, 2.0))
                       + 11.0 * std::exp (-0.5 * std::pow (std::log2 (f / 1340.0) / 0.06, 2.0))
                       + 16.0 * std::exp (-0.5 * std::pow (std::log2 (f / 2150.0) / 0.06, 2.0))
                       + 13.0 * std::exp (-0.5 * std::pow (std::log2 (f / 3360.0) / 0.05, 2.0))
                       + 11.0 * std::exp (-0.5 * std::pow (std::log2 (f / 5780.0) / 0.04, 2.0))
                       + 2.2 * std::sin (static_cast<double> (k) * 1.37);

            double cut = 0.0;
            if (! missing && ! bypassed && param (sd::depthIndex) > 0.0f && f >= lo && f <= hi)
            {
                const double sensHere = std::max (sd::sensitivityDbAt (*model, f, 0), sd::sensitivityDbAt (*model, f, 1));
                const double win = sd::windowWeightAt (*model, f, 48000.0);
                const double peaks = 0.85 * std::exp (-0.5 * std::pow (std::log2 (f / 1340.0) / 0.07, 2.0))
                                   + 1.00 * std::exp (-0.5 * std::pow (std::log2 (f / 2150.0) / 0.07, 2.0))
                                   + 0.72 * std::exp (-0.5 * std::pow (std::log2 (f / 3360.0) / 0.06, 2.0))
                                   + 0.65 * std::exp (-0.5 * std::pow (std::log2 (f / 5780.0) / 0.05, 2.0))
                                   + 0.45 * std::exp (-0.5 * std::pow (std::log2 (f / 4800.0) / 0.08, 2.0))
                                   + 0.40 * std::exp (-0.5 * std::pow (std::log2 (f / 7200.0) / 0.08, 2.0))
                                   + 0.55 * std::exp (-0.5 * std::pow (std::log2 (f / 145.0)  / 0.14, 2.0))
                                   + 0.40 * std::exp (-0.5 * std::pow (std::log2 (f / 220.0)  / 0.14, 2.0));
                const double weight = std::max (0.18, 1.0 + sensHere * 0.12);
                cut = std::min (cap, 3.8 * peaks * weight * depthScale * win);
            }
            smoothIn0[static_cast<size_t> (k)]  = static_cast<float> (in0);
            smoothIn1[static_cast<size_t> (k)]  = static_cast<float> (in0 - 1.5);
            smoothCut0[static_cast<size_t> (k)] = static_cast<float> (cut);
            smoothCut1[static_cast<size_t> (k)] = static_cast<float> (cut * 0.88);
        }

        float deepest = 0.0f;
        for (int k = 0; k < kPts; ++k)
            deepest = std::max ({ deepest, smoothCut0[static_cast<size_t> (k)], smoothCut1[static_cast<size_t> (k)] });

        tel.deepestCutDb = deepest;
        tel.vuDbL = -20.7f;
        tel.vuDbR = -20.8f;
        tel.peakDbL = -4.1f;
        tel.peakDbR = -4.4f;
        tel.clipL = false;
        tel.clipR = false;
        vuL = tel.vuDbL;
        vuR = tel.vuDbR;

        for (int i = 0; i < sd::historyPoints; ++i)
        {
            const float u = static_cast<float> (i) / static_cast<float> (sd::historyPoints - 1);
            const float wave = 0.35f + 0.65f * std::max (0.0f, std::sin (u * 21.0f)) * (0.45f + 0.55f * std::sin (u * 5.0f + 0.7f));
            tel.reductionHistoryDb[static_cast<size_t> (i)] = deepest * wave;
        }
        tel.keyStatus = keyStatusNow();
        tel.latencySamples = sd::latencyFor (48000.0, param (sd::lowLatencyIndex) >= 0.5f);
        tel.latencyMs = 1000.0f * static_cast<float> (tel.latencySamples) / 48000.0f;
    }

    void MrSootherView::triggerTimerTickForTest()
    {
        timerCallback();
    }

    void MrSootherView::timerCallback()
    {
        bool changed = false;
        if (const int ch = channel(); ch >= 0)
        {
            for (int i = 0; i < sd::paramCount; ++i)
            {
                const auto* sp = specAt (i);
                if (sp == nullptr)
                    continue;
                if (const auto v = studio.automatedValue (model::AutomationTarget::effectParam, ch, effectId, sp->id))
                {
                    const float sv = sanitizeParam (i, *v);
                    if (std::fabs (sv - values[static_cast<size_t> (i)]) > 1.0e-4f)
                    {
                        values[static_cast<size_t> (i)] = sv;
                        changed = true;
                    }
                }
            }
        }
        if (changed)
        {
            curveDirty = true;
            buildLayout();
        }
        syncModel();

        if (! previewActive && ! testTelInjected)
        {
            sd::Telemetry snap;
            bool have = false;
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                snap = sd::readTelemetry (*fx);
                have = true;
                const auto liveAud = sd::auditionMode (*fx);
                if (liveAud != audition)
                {
                    audition = liveAud;
                    buildLayout();
                    changed = true;
                }
            }
            const float vmax = std::max (snap.vuDbL, snap.vuDbR);
            const bool audible = have && vmax > -90.0f;
            liveAudio = audible;
            const float alpha = audible ? 0.50f : 0.25f;
            for (size_t i = 0; i < static_cast<size_t> (kPts); ++i)
            {
                smoothIn0[i]  += ((have ? snap.inputSpectrumDb0[i] : -120.0f) - smoothIn0[i]) * alpha;
                smoothIn1[i]  += ((have ? snap.inputSpectrumDb1[i] : -120.0f) - smoothIn1[i]) * alpha;
                smoothCut0[i] += ((have ? snap.cutDb0[i] : 0.0f) - smoothCut0[i]) * 0.60f;
                smoothCut1[i] += ((have ? snap.cutDb1[i] : 0.0f) - smoothCut1[i]) * 0.60f;
            }
            vuL += (snap.vuDbL - vuL) * 0.40f;
            vuR += (snap.vuDbR - vuR) * 0.40f;
            const bool keyChanged = snap.keyStatus != tel.keyStatus;
            tel = snap;
            if (keyChanged)
                buildLayout();
            if ((audible && ! holdActive) || changed || animating())
                repaint();
        }
        else if (changed)
        {
            repaint();
        }
    }
}
