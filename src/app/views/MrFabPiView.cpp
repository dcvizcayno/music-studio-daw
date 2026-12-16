#include "MrFabPiView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ms::app
{
    using namespace ui;
    namespace fp = dsp::mrFabPi;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr int compactHeaderPx = 30;
        constexpr double kSr = 48000.0;
        constexpr int kPts = fp::spectrumPoints;

        // Non-ASCII glyphs are built at run time so every narrow literal in this file stays pure ASCII.
        [[nodiscard]] juce::String dotChar()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b7)); }
        [[nodiscard]] juce::String timesChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00d7)); }
        [[nodiscard]] juce::String arrowChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2192)); }
        [[nodiscard]] juce::String minusChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2212)); }
        [[nodiscard]] juce::String plusMinus() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b1)); }
        [[nodiscard]] juce::String phaseChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00d8)); }

        constexpr std::array<const char*, 10> kShapeNames { "Bell", "Low Shelf", "Low Cut", "High Shelf", "High Cut", "Notch", "Band Pass", "Tilt Shelf", "Flat Tilt", "All Pass" };
        constexpr std::array<const char*, 12> kPlaceNames { "Stereo", "Left", "Right", "Mid", "Side", "All", "Center", "L/R", "Lss/Rss", "Lsr/Rsr", "LFE", "Heights" };
        constexpr std::array<const char*, 3> kModeNames { "Zero Latency", "Natural Phase", "Linear Phase" };
        constexpr std::array<const char*, 3> kModeShort { "Zero", "Natural", "Linear" };
        constexpr std::array<const char*, 5> kResNames { "Low", "Medium", "High", "Very High", "Maximum" };
        constexpr std::array<const char*, 3> kCharNames { "Clean", "Subtle", "Warm" };
        constexpr std::array<double, 4> kRanges { 3.0, 6.0, 12.0, 30.0 };

        // ---------------------------------------------------------------------------------------------
        // Contrast-safe colours. Every drawn colour is a token; the accent only falls back to `text`.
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
        /** A content colour (band colour) made safe as a stroke or fill over `bg` (3:1), else the text token. */
        [[nodiscard]] juce::Colour contentOn (juce::Colour c, juce::Colour bg) noexcept
        {
            return contrastOf (c, bg) >= 3.0 ? c : colour::text;
        }
        [[nodiscard]] juce::Colour hiFill (bool on) noexcept            { return on ? colour::accent : colour::textDim; }
        [[nodiscard]] juce::Colour hiStroke (bool on, juce::Colour bg) noexcept { return on ? accentOn (bg, 3.0) : colour::textDim; }
        [[nodiscard]] juce::Colour hiText (bool on, juce::Colour bg) noexcept   { return on ? accentOn (bg, 4.5) : colour::textDim; }
        /** Text that stays >= 4.5:1 on `bg`: the first of dim, text that passes. */
        [[nodiscard]] juce::Colour readableOn (juce::Colour bg) noexcept
        {
            if (contrastOf (colour::textDim, bg) >= 4.5) return colour::textDim;
            return colour::text;
        }

        // ---------------------------------------------------------------------------------------------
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

        /** Sound parameters only: Active, Solo, Freeze, Piano and Layout are view state and never belong to a preset or an A/B bank. */
        [[nodiscard]] bool isSoundParam (int i) noexcept
        {
            return i != fp::activeIndex && i != fp::soloBandIndex && i != fp::analyzerFreezeIndex && i != fp::pianoVisibleIndex
                   && i != fp::channelLayoutIndex;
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
            if (hz >= 10000.0) return juce::String (hz / 1000.0, 1) + "k";
            if (hz >= 1000.0)  return juce::String (hz / 1000.0, 2) + "k";
            if (hz >= 100.0)   return juce::String (juce::roundToInt (hz));
            return juce::String (hz, 1);
        }
        [[nodiscard]] juce::String formatDb (double db, int decimals = 1)
        {
            double r = std::round (db * std::pow (10.0, decimals)) / std::pow (10.0, decimals);
            if (r == 0.0) r = 0.0;
            return juce::String (r > 0.0 ? "+" : "") + juce::String (r, decimals).replace ("-", minusChar());
        }

        [[nodiscard]] juce::Point<float> onCircle (float cx, float cy, float r, float angleRad) noexcept
        {
            return { cx + r * std::sin (angleRad), cy - r * std::cos (angleRad) };
        }

        struct Scaled
        {
            virtual ~Scaled() = default;
            float ui = 1.0f;   ///< device pixels per design unit
        };

        /** Draws text inside `r` (design units, under a scale transform of `ui`). The font starts at `px`, shrinks
            to fit the width down to `minDevicePx` device pixels, and only then falls back to an ellipsis. */
        void drawFit (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification just,
                      float px, Weight weight, float ui, float minDevicePx = 8.5f, bool mono = false, float tracking = 0.0f)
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
    }

    // =========================================================================================
    /** Button drawn from tokens: navigation chevrons, preset field, compare, power, chips, pills and toggles. */
    struct MrFabPiView::Btn final : public juce::Button, public Scaled
    {
        enum class Kind { prev, next, field, compare, power, chip, pill, toggle };

        Btn (MrFabPiView& o, Kind k, const juce::String& text, const juce::String& tip, float rad = 7.0f)
            : juce::Button (text), owner (o), kind (k), radius (rad)
        {
            setClickingTogglesState (false);
            setWantsKeyboardFocus (true);
            setTitle (tip);
            setTooltip (tip);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void setOn (bool on) { if (getToggleState() != on) { setToggleState (on, juce::dontSendNotification); repaint(); } }
        void setLabel (const juce::String& t) { if (getButtonText() != t) { setButtonText (t); repaint(); } }
        float minPx = 8.0f;
        bool dimmed = false;

        void paintButton (juce::Graphics& g, bool hovering, bool down) override
        {
            g.addTransform (juce::AffineTransform::scale (ui));
            const float w = static_cast<float> (getWidth()) / ui, h = static_cast<float> (getHeight()) / ui;
            const juce::Rectangle<float> b (0.0f, 0.0f, w, h);
            const bool active = getToggleState();
            const bool byp = owner.bypassed;

            juce::Colour fill = down ? colour::controlDown : (hovering ? colour::controlHover : colour::control);
            juce::Colour stroke = colour::line;
            juce::Colour ink = dimmed ? colour::textDim : colour::text;

            if (kind == Kind::power)
            {
                const bool on = ! byp;
                fill = on ? colour::accent : fill;
                stroke = on ? colour::accent : colour::lineStrong;
                ink = on ? textOnColour (colour::accent) : colour::text;
            }
            else if (kind == Kind::pill && active)
            {
                fill = hiFill (! byp);
                stroke = fill;
                ink = textOnColour (fill);
            }
            else if (active)
            {
                stroke = hiStroke (! byp, fill);
                ink = hiText (! byp, fill);
            }

            const auto body = b.reduced (1.0f);
            g.setColour (fill);
            g.fillRoundedRectangle (body, radius);
            g.setColour (stroke);
            g.drawRoundedRectangle (body, radius, 1.0f);
            if (hasKeyboardFocus (true) || (hovering && kind != Kind::power))
            {
                g.setColour (hasKeyboardFocus (true) ? colour::accent : colour::lineStrong);
                g.drawRoundedRectangle (body.reduced (1.0f), std::max (1.0f, radius - 1.0f), hasKeyboardFocus (true) ? 2.0f : 1.0f);
            }

            g.setColour (ink);
            switch (kind)
            {
                case Kind::prev:
                case Kind::next:
                {
                    const float dir = kind == Kind::prev ? -1.0f : 1.0f;
                    juce::Path p;
                    const float cx = w * 0.5f, cy = h * 0.5f;
                    p.startNewSubPath (cx - dir * 3.0f, cy - 6.0f);
                    p.lineTo (cx + dir * 3.0f, cy);
                    p.lineTo (cx - dir * 3.0f, cy + 6.0f);
                    g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    break;
                }
                case Kind::field:
                {
                    drawFit (g, getButtonText(), { 13.0f, 0.0f, w - 40.0f, h }, juce::Justification::centredLeft, 14.0f, Weight::medium, ui, 8.5f);
                    juce::Path c;
                    c.startNewSubPath (w - 22.0f, h * 0.5f - 2.0f);
                    c.lineTo (w - 17.0f, h * 0.5f + 3.0f);
                    c.lineTo (w - 12.0f, h * 0.5f - 2.0f);
                    g.setColour (colour::textDim);
                    g.strokePath (c, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    break;
                }
                case Kind::power:
                {
                    const float cx = 20.0f, cy = h * 0.5f;
                    juce::Path p;
                    p.addCentredArc (cx, cy, 8.0f, 8.0f, 0.0f, 0.69f, kPi * 2.0f - 0.69f, true);
                    p.startNewSubPath (cx, cy - 10.0f);
                    p.lineTo (cx, cy);
                    g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    drawFit (g, byp ? "Bypass" : "Active", { 34.0f, 0.0f, w - 38.0f, h }, juce::Justification::centred, 14.0f, Weight::semibold, ui, 8.5f);
                    break;
                }
                case Kind::chip:
                    drawFit (g, getButtonText(), b.reduced (3.0f, 0.0f), juce::Justification::centred, 10.5f, Weight::medium, ui, minPx);
                    break;
                case Kind::compare:
                case Kind::pill:
                case Kind::toggle:
                    drawFit (g, getButtonText(), b.reduced (4.0f, 0.0f), juce::Justification::centred, 13.0f, Weight::semibold, ui, minPx);
                    break;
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
            g.setColour (hovering || dragging ? colour::accent : colour::textDim);
            for (int i = 0; i < 3; ++i)
            {
                const float inset = 2.0f + static_cast<float> (i) * 4.0f;
                g.drawLine (r.getRight() - inset, r.getBottom(), r.getRight(), r.getBottom() - inset, 1.3f);
            }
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
            const float dx = static_cast<float> (delta.x) / static_cast<float> (MrFabPiView::baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (MrFabPiView::baseHeight);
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
            // Resets this window only; the saved default size is untouched.
            if (owner.onScaleRequested)
                owner.onScaleRequested (MrFabPiView::defaultScale);
        }

        MrFabPiView& owner;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // =========================================================================================
    namespace
    {
        /** Scrollable, token-styled rendering of the built-in guide for the Help dialog. */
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

        juce::Component::SafePointer<juce::DialogWindow>& rackWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }
    }

    // =========================================================================================
    /** "All controls" rack: every global parameter and the selected band's parameters as plain stock controls. */
    struct MrFabPiView::Rack final : public juce::Component, private juce::Timer
    {
        struct Row
        {
            int index = -1;       ///< parameter index at the time of creation (band rows re-point on band change)
            int offset = -1;      ///< band parameter offset, -1 for globals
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
        ~Rack() override { viewport.setViewedComponent (nullptr, false); }

        void build (Row& r)
        {
            const auto* sp = specAt (r.index);
            if (sp == nullptr)
                return;
            r.label.setText (juce::String::fromUTF8 (sp->name), juce::dontSendNotification);
            r.label.setFont (font (type::body, Weight::semibold));
            r.label.setColour (juce::Label::textColourId, colour::text);
            r.label.setJustificationType (juce::Justification::centredLeft);
            const int idx = r.index;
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
                r.toggle.setButtonText (juce::String::fromUTF8 (sp->name));
                r.toggle.setTitle (juce::String::fromUTF8 (sp->name));
                r.toggle.onClick = [this, rp] { if (! syncing) owner.setChoice (rp->index, rp->toggle.getToggleState() ? 1.0f : 0.0f); };
            }
            else
            {
                r.slider.setSliderStyle (juce::Slider::LinearHorizontal);
                r.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 86, 22);
                r.slider.setRange (static_cast<double> (sp->min), static_cast<double> (sp->max), 0.0);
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
            (void) idx;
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
                if (r->isChoice)
                    r->combo.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
                else if (r->isToggle)
                    r->toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
                else if (! r->slider.isMouseButtonDown())
                    r->slider.setValue (static_cast<double> (v), juce::dontSendNotification);
            }
            syncing = false;
        }

        void timerCallback() override { sync(); }
        void paint (juce::Graphics& g) override { g.fillAll (colour::panel); }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::lg);
            bandBox.setBounds (r.removeFromTop (30));
            r.removeFromTop (space::sm);
            viewport.setBounds (r);
            const int rowH = 34, w = std::max (200, viewport.getMaximumVisibleWidth());
            int y = 0;
            for (auto& row : rows)
            {
                if (row->offset == 0)
                    y += 10;   // gap before the band section
                row->label.setBounds (0, y, 150, rowH - 4);
                const juce::Rectangle<int> c (156, y, w - 160, rowH - 4);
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
    namespace
    {
        enum class PF { shape, freq, gain, q, slope, place, dynRange, dynThresh, trigger, split, solo, spectral, extSc, bypass, remove };
        constexpr int kFieldCount = 15;

        [[nodiscard]] const char* fieldLabel (PF f)
        {
            switch (f)
            {
                case PF::shape: return "SHAPE";   case PF::freq: return "FREQ";     case PF::gain: return "GAIN";
                case PF::q: return "Q";           case PF::slope: return "SLOPE";    case PF::place: return "PLACE";
                case PF::dynRange: return "DYN";  case PF::dynThresh: return "THRESH"; case PF::trigger: return "TRIGGER";
                case PF::split: return "Split";   case PF::solo: return "Solo";      case PF::spectral: return "Spectral";
                case PF::extSc: return "Ext SC";  case PF::bypass: return "Bypass";  case PF::remove: return "Delete";
            }
            return "";
        }
        [[nodiscard]] bool isNumberField (PF f) { return f == PF::freq || f == PF::gain || f == PF::q || f == PF::slope || f == PF::dynRange || f == PF::dynThresh; }
        [[nodiscard]] bool isMenuField (PF f) { return f == PF::shape || f == PF::place; }
    }

    struct MrFabPiView::Pill final : public juce::Component, public Scaled
    {
        static constexpr float W = 640.0f, H = 80.0f;
        struct Region { PF f; juce::Rectangle<float> r; };

        explicit Pill (MrFabPiView& o) : owner (o)
        {
            setOpaque (false);
            setTitle ("Band inspector");
            setWantsKeyboardFocus (false);
            const float y1 = 6.0f, h1 = 33.0f, y2 = 45.0f, h2 = 28.0f;
            regions = {
                { PF::shape, { 8, y1, 92, h1 } },     { PF::freq, { 106, y1, 80, h1 } },   { PF::gain, { 192, y1, 72, h1 } },
                { PF::q, { 270, y1, 60, h1 } },       { PF::slope, { 336, y1, 82, h1 } },  { PF::place, { 424, y1, 92, h1 } },
                { PF::dynRange, { 522, y1, 88, h1 } },
                { PF::trigger, { 92, y2, 62, h2 } },  { PF::dynThresh, { 160, y2, 80, h2 } }, { PF::split, { 246, y2, 50, h2 } },
                { PF::solo, { 302, y2, 46, h2 } },    { PF::spectral, { 354, y2, 56, h2 } }, { PF::extSc, { 416, y2, 62, h2 } },
                { PF::bypass, { 484, y2, 66, h2 } },  { PF::remove, { 556, y2, 54, h2 } } };
        }

        [[nodiscard]] int band() const noexcept { return owner.selBand; }

        [[nodiscard]] bool enabledField (PF f) const
        {
            const int b = band();
            if (b < 0) return false;
            const auto shape = static_cast<fp::Shape> (juce::jlimit (0, 9, juce::roundToInt (owner.bandValue (b, fp::bShape))));
            const bool gainShape = shape == fp::Shape::bell || shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf
                                   || shape == fp::Shape::tiltShelf || shape == fp::Shape::flatTilt;
            const bool specShape = shape == fp::Shape::bell || shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf;
            const bool cut = shape == fp::Shape::lowCut || shape == fp::Shape::highCut;
            switch (f)
            {
                case PF::gain: return gainShape;
                case PF::dynRange: case PF::dynThresh: case PF::trigger: case PF::extSc: return gainShape;
                case PF::spectral: return specShape;
                case PF::q: return shape != fp::Shape::flatTilt && owner.bandValue (b, fp::bSlope) > 6.5f + 0.0f * (cut ? 1.0f : 0.0f);
                case PF::slope: return shape != fp::Shape::flatTilt;
                default: return true;
            }
        }

        [[nodiscard]] juce::String valueText (PF f) const
        {
            const int b = band();
            if (b < 0) return {};
            using namespace fp;
            const auto shape = static_cast<Shape> (juce::jlimit (0, 9, juce::roundToInt (owner.bandValue (b, bShape))));
            switch (f)
            {
                case PF::shape: return kShapeNames[static_cast<size_t> (shape)];
                case PF::freq:  return formatHz (owner.bandValue (b, bFreq)) + " Hz";
                case PF::gain:  return enabledField (f) ? formatDb (owner.bandValue (b, bGain)) + " dB" : juce::String ("--");
                case PF::q:     return juce::String (owner.bandValue (b, bQ), 2);
                case PF::slope:
                {
                    const float s = effectiveSlope (shape, owner.bandValue (b, bSlope));
                    if (s >= brickwallSlope && (shape == Shape::lowCut || shape == Shape::highCut)) return "Brickwall";
                    return juce::String (juce::roundToInt (s)) + " dB/oct";
                }
                case PF::place: return kPlaceNames[static_cast<size_t> (juce::jlimit (0, 11, juce::roundToInt (owner.bandValue (b, bPlace))))];
                case PF::dynRange:
                {
                    const float v = owner.bandValue (b, bDynRange);
                    return std::fabs (v) < 0.05f ? juce::String ("Static") : formatDb (v) + " dB";
                }
                case PF::dynThresh: return owner.bandValue (b, bDynThresh) > 0.5f ? juce::String ("Auto") : juce::String (juce::roundToInt (owner.bandValue (b, bDynThresh))) + " dB";
                case PF::trigger:   return owner.bandValue (b, bDynTrigger) > 0.5f ? "Free" : "Band";
                default: return {};
            }
        }

        [[nodiscard]] bool toggleState (PF f) const
        {
            const int b = band();
            if (b < 0) return false;
            using namespace fp;
            switch (f)
            {
                case PF::solo: return juce::roundToInt (owner.param (soloBandIndex)) == b;
                case PF::spectral: return owner.bandValue (b, bSpectral) > 0.5f;
                case PF::extSc: return owner.bandValue (b, bDynExtSc) > 0.5f;
                case PF::bypass: return juce::roundToInt (owner.bandValue (b, bEnabled)) == 2;
                case PF::trigger: return owner.bandValue (b, bDynTrigger) > 0.5f;
                default: return false;
            }
        }

        void paint (juce::Graphics& g) override
        {
            if (band() < 0)
                return;
            g.addTransform (juce::AffineTransform::scale (ui));
            const bool on = ! owner.bypassed;
            const auto bg = colour::panel;
            const juce::Rectangle<float> box (0.5f, 0.5f, W - 1.0f, H - 1.0f);
            g.setColour (bg.withAlpha (0.97f));
            g.fillRoundedRectangle (box, 12.0f);
            const auto bandCol = bandColour (band() % 7);
            g.setColour (contentOn (bandCol, bg));
            g.drawRoundedRectangle (box, 12.0f, 1.5f);

            // Title block (row 2, left)
            g.setColour (contentOn (bandCol, bg));
            g.fillEllipse (10.0f, 52.0f, 12.0f, 12.0f);
            g.setColour (textOnColour (contentOn (bandCol, bg)));
            drawFit (g, juce::String (band() + 1), { 10.0f, 52.0f, 12.0f, 12.0f }, juce::Justification::centred, 8.0f, Weight::semibold, ui, 6.0f, true);
            g.setColour (hiText (on, bg));
            drawFit (g, "BAND " + juce::String (band() + 1), { 26.0f, 48.0f, 62.0f, 20.0f }, juce::Justification::centredLeft, 11.0f, Weight::semibold, ui, 7.5f, false, 0.05f);

            for (const auto& rg : regions)
            {
                const bool enabled = enabledField (rg.f);
                const bool hot = hoverField == rg.f && enabled;
                const bool num = isNumberField (rg.f);
                const bool menu = isMenuField (rg.f);
                const bool tog = ! num && ! menu;
                const bool state = tog && toggleState (rg.f);
                juce::Colour fill = hot ? colour::controlHover : colour::control;
                juce::Colour ink = enabled ? colour::text : colour::textDim;
                juce::Colour stroke = colour::line;
                if (state && rg.f != PF::trigger)
                {
                    fill = hiFill (on);
                    stroke = fill;
                    ink = textOnColour (fill);
                }
                else if (rg.f == PF::remove)
                    ink = colour::text;
                g.setColour (fill);
                g.fillRoundedRectangle (rg.r, 6.0f);
                g.setColour (draggingField == rg.f ? colour::accent : stroke);
                g.drawRoundedRectangle (rg.r.reduced (0.5f), 6.0f, draggingField == rg.f ? 1.6f : 1.0f);
                if (num || menu || rg.f == PF::trigger)
                {
                    const float labelH = rg.f == PF::trigger || rg.f == PF::dynThresh ? 0.0f : 11.0f;
                    if (rg.r.getHeight() > 30.0f)
                    {
                        g.setColour (readableOn (fill));
                        drawFit (g, fieldLabel (rg.f), { rg.r.getX() + 6.0f, rg.r.getY() + 2.0f, rg.r.getWidth() - 12.0f, labelH }, juce::Justification::centredLeft, 9.0f, Weight::semibold, ui, 7.0f, false, 0.06f);
                    }
                    g.setColour (enabled ? (hot ? colour::text : hiText (on, fill)) : colour::textDim);
                    const auto vr = rg.r.getHeight() > 30.0f ? juce::Rectangle<float> (rg.r.getX() + 6.0f, rg.r.getY() + 12.0f, rg.r.getWidth() - 12.0f, 19.0f)
                                                             : rg.r.reduced (6.0f, 0.0f);
                    const juce::String text = rg.f == PF::dynThresh ? "Thr " + valueText (rg.f) : (rg.f == PF::trigger ? "Trig " + valueText (rg.f) : valueText (rg.f));
                    drawFit (g, text, vr, juce::Justification::centredLeft, 13.0f, Weight::semibold, ui, 7.5f, true);
                    if (menu)
                    {
                        juce::Path c;
                        const float cx = rg.r.getRight() - 12.0f, cy = rg.r.getY() + 22.0f;
                        c.startNewSubPath (cx - 3.5f, cy - 1.5f);
                        c.lineTo (cx, cy + 2.0f);
                        c.lineTo (cx + 3.5f, cy - 1.5f);
                        g.setColour (colour::textDim);
                        g.strokePath (c, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    }
                }
                else
                {
                    g.setColour (ink);
                    drawFit (g, fieldLabel (rg.f), rg.r.reduced (3.0f, 0.0f), juce::Justification::centred, 12.0f, Weight::semibold, ui, 7.5f);
                }
            }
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
            const auto nf = rg != nullptr ? rg->f : PF::remove;
            const bool any = rg != nullptr;
            if (any != hoverAny || (any && nf != hoverField))
            {
                hoverAny = any;
                hoverField = nf;
                if (! any) hoverField = PF::remove;
                repaint();
            }
            setMouseCursor (rg != nullptr && isNumberField (rg->f) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::PointingHandCursor);
        }
        void mouseExit (const juce::MouseEvent&) override { hoverAny = false; hoverField = PF::remove; repaint(); }

        [[nodiscard]] float currentValue (PF f) const
        {
            using namespace fp;
            const int b = band();
            switch (f)
            {
                case PF::freq: return owner.bandValue (b, bFreq);
                case PF::gain: return owner.bandValue (b, bGain);
                case PF::q: return owner.bandValue (b, bQ);
                case PF::slope: return owner.bandValue (b, bSlope);
                case PF::dynRange: return owner.bandValue (b, bDynRange);
                case PF::dynThresh: return owner.bandValue (b, bDynThresh);
                default: return 0.0f;
            }
        }

        void applyNumber (PF f, float v, bool checkpoint)
        {
            using namespace fp;
            const int b = band();
            if (b < 0) return;
            switch (f)
            {
                case PF::freq: owner.setBandValue (b, bFreq, static_cast<float> (owner.snapFreq (v)), checkpoint); break;
                case PF::gain: owner.setBandValue (b, bGain, v, checkpoint); break;
                case PF::q: owner.setBandValue (b, bQ, v, checkpoint); break;
                case PF::slope: owner.setBandValue (b, bSlope, v, checkpoint); break;
                case PF::dynRange: owner.setBandValue (b, bDynRange, v, checkpoint); break;
                case PF::dynThresh: owner.setBandValue (b, bDynThresh, v, checkpoint); break;
                default: break;
            }
        }

        [[nodiscard]] static int offsetOf (PF f)
        {
            using namespace fp;
            switch (f)
            {
                case PF::freq: return bFreq;  case PF::gain: return bGain;  case PF::q: return bQ;  case PF::slope: return bSlope;
                case PF::dynRange: return bDynRange;  case PF::dynThresh: return bDynThresh;  case PF::shape: return bShape;
                case PF::place: return bPlace;  case PF::trigger: return bDynTrigger;  case PF::spectral: return bSpectral;
                case PF::extSc: return bDynExtSc;
                default: return bEnabled;
            }
        }

        [[nodiscard]] float dragValue (PF f, float start, float dyUp, bool fine) const
        {
            const float k = fine ? 0.1f : 1.0f;
            switch (f)
            {
                case PF::freq: return std::clamp (start * std::pow (2.0f, dyUp * k / 48.0f), 10.0f, 30000.0f);
                case PF::gain: return std::clamp (start + dyUp * k * 0.1f, -30.0f, 30.0f);
                case PF::q: return std::clamp (start * std::pow (2.0f, dyUp * k / 40.0f), 0.025f, 40.0f);
                case PF::slope: return std::clamp (start + dyUp * k * 0.5f, 0.0f, 97.0f);
                case PF::dynRange: return std::clamp (start + dyUp * k * 0.1f, -30.0f, 30.0f);
                case PF::dynThresh: return std::clamp ((start > 0.5f ? -30.0f : start) + dyUp * k * 0.3f, -60.0f, 1.0f);
                default: return start;
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const auto* rg = regionAt (toDesignLocal (e.position));
            if (rg == nullptr || band() < 0)
                return;
            owner.grabKeyboardFocus();
            const PF f = rg->f;
            if (! enabledField (f) && f != PF::bypass && f != PF::remove && f != PF::split && f != PF::solo)
                return;
            if (owner.midiLearn && (isNumberField (f) || f == PF::spectral || f == PF::extSc))
            {
                owner.midiArm (fp::bandParam (band(), offsetOf (f)));
                return;
            }
            using namespace fp;
            const int b = band();
            if (isNumberField (f))
            {
                draggingField = f;
                startY = e.position.y;
                startValue = currentValue (f);
                gestureOpen = false;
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
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (rg->r.transformedBy (juce::AffineTransform::scale (ui)).toNearestInt())),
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
                case PF::trigger: owner.setBandValue (b, bDynTrigger, owner.bandValue (b, bDynTrigger) > 0.5f ? 0.0f : 1.0f, true); break;
                case PF::split:   owner.splitBand (b); break;
                case PF::solo:    owner.toggleSolo (b); break;
                case PF::spectral: owner.setBandValue (b, bSpectral, owner.bandValue (b, bSpectral) > 0.5f ? 0.0f : 1.0f, true); break;
                case PF::extSc:   owner.setBandValue (b, bDynExtSc, owner.bandValue (b, bDynExtSc) > 0.5f ? 0.0f : 1.0f, true); break;
                case PF::bypass:  owner.setBandValue (b, bEnabled, juce::roundToInt (owner.bandValue (b, bEnabled)) == 2 ? 1.0f : 2.0f, true); break;
                case PF::remove:  owner.removeBand (b); break;
                default: break;
            }
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (draggingField == PF::remove || ! isNumberField (draggingField) || band() < 0)
                return;
            const float dyUp = (startY - e.position.y) / ui;
            const float v = dragValue (draggingField, startValue, dyUp, e.mods.isShiftDown());
            if (! gestureOpen)
            {
                gestureOpen = true;
                owner.beginGesture (fp::bandParam (band(), offsetOf (draggingField)), true);
            }
            applyNumber (draggingField, v, false);
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (gestureOpen && band() >= 0)
                owner.beginGesture (fp::bandParam (band(), offsetOf (draggingField)), false);
            gestureOpen = false;
            draggingField = PF::remove;
            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const auto* rg = regionAt (toDesignLocal (e.position));
            if (rg == nullptr || band() < 0 || ! isNumberField (rg->f))
                return;
            if (rg->f == PF::dynThresh && owner.bandValue (band(), fp::bDynThresh) <= 0.5f)
            {
                owner.setBandValue (band(), fp::bDynThresh, 1.0f, true);   // back to Auto
                return;
            }
            const auto r = rg->r.transformedBy (juce::AffineTransform::scale (ui)).toNearestInt();
            owner.beginTextEntry (band(), static_cast<int> (rg->f), r.translated (getX(), getY()));
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            const auto* rg = regionAt (toDesignLocal (e.position));
            if (rg == nullptr || band() < 0 || ! isNumberField (rg->f) || ! enabledField (rg->f) || w.deltaY == 0.0f)
                return;
            const float dir = w.deltaY > 0.0f ? 1.0f : -1.0f;
            const PF f = rg->f;
            float v = currentValue (f);
            if (f == PF::freq) v *= std::pow (2.0f, dir / 12.0f);
            else if (f == PF::gain) v += dir * (e.mods.isShiftDown() ? 0.1f : 0.5f);
            else if (f == PF::q) v *= std::pow (2.0f, dir * 0.1f);
            else if (f == PF::slope) v += dir * 6.0f;
            else if (f == PF::dynRange) v += dir * 0.5f;
            else if (f == PF::dynThresh) v = (v > 0.5f ? -30.0f : v) + dir * 1.0f;
            owner.beginGesture (fp::bandParam (band(), offsetOf (f)), true);
            applyNumber (f, v, false);
            owner.beginGesture (fp::bandParam (band(), offsetOf (f)), false);
            repaint();
        }

        MrFabPiView& owner;
        std::vector<Region> regions;
        PF hoverField = PF::remove, draggingField = PF::remove;
        bool hoverAny = false, gestureOpen = false;
        float startY = 0.0f, startValue = 0.0f;
    };

    // =========================================================================================
    /** The Instance List and EQ Match panels, drawn over the left of the canvas. */
    struct MrFabPiView::SidePanel final : public juce::Component, public Scaled
    {
        static constexpr float W = 262.0f, H = 344.0f;
        enum class Kind { instances, match } kind = Kind::instances;

        explicit SidePanel (MrFabPiView& o) : owner (o)
        {
            setOpaque (false);
            setTitle ("Side panel");
            matchIn.fill (-120.0f);
            matchRef.fill (-120.0f);
        }

        // ---- shared state ---------------------------------------------------------------------
        std::vector<fp::InstanceInfo> list;
        std::uint64_t selfId = 0, refId = 0;
        std::vector<std::uint64_t> pinned;
        int scroll = 0;
        std::array<float, kPts> collision {};
        bool collisionOn = false;

        // match
        std::array<float, kPts> matchIn {}, matchRef {};
        int inFrames = 0, refFrames = 0;
        bool learnIn = false, learnRef = false;
        int matchBands = 8;
        int refSource = 0;   ///< 0 saved, 1 side-chain, 2 reference instance
        juce::String note;

        void refreshList()
        {
            list = fp::instances();
            if (const auto* fx = owner.studio.player().builtInEffect (owner.effectId))
                selfId = fp::instanceId (*fx);
            // Collisions against the chosen reference.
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

        // ---- layout -----------------------------------------------------------------------------
        struct Hit { int id; juce::Rectangle<float> r; };
        std::vector<Hit> hits;
        enum { hitRow = 100, hitPin = 300, hitLearnIn = 1, hitSource = 2, hitLearnRef = 3, hitBandsMinus = 4, hitBandsPlus = 5,
               hitMatch = 6, hitSave = 7, hitClear = 8, hitClose = 9, hitTabInst = 10, hitTabMatch = 11, hitScrollUp = 12, hitScrollDown = 13 };

        void paintButton (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text, bool on, bool hot, int id)
        {
            juce::Colour fill = on ? hiFill (! owner.bypassed) : (hot ? colour::controlHover : colour::control);
            g.setColour (fill);
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (on ? fill : colour::line);
            g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
            g.setColour (on ? textOnColour (fill) : colour::text);
            drawFit (g, text, r.reduced (4.0f, 0.0f), juce::Justification::centred, 12.0f, Weight::semibold, ui, 7.5f);
            hits.push_back ({ id, r });
        }

        void paint (juce::Graphics& g) override
        {
            g.addTransform (juce::AffineTransform::scale (ui));
            hits.clear();
            const bool on = ! owner.bypassed;
            const auto bg = colour::panel;
            const juce::Rectangle<float> box (0.5f, 0.5f, W - 1.0f, H - 1.0f);
            g.setColour (bg.withAlpha (0.97f));
            g.fillRoundedRectangle (box, 12.0f);
            g.setColour (hiStroke (on, bg));
            g.drawRoundedRectangle (box, 12.0f, 1.2f);

            paintButton (g, { 10, 8, 118, 24 }, "Instance List", kind == Kind::instances, false, hitTabInst);
            paintButton (g, { 134, 8, 90, 24 }, "EQ Match", kind == Kind::match, false, hitTabMatch);
            paintButton (g, { 230, 8, 24, 24 }, timesChar(), false, false, hitClose);

            if (kind == Kind::instances)
                paintInstances (g);
            else
                paintMatch (g);
        }

        void paintInstances (juce::Graphics& g)
        {
            const bool on = ! owner.bypassed;
            g.setColour (colour::textDim);
            drawFit (g, juce::String (static_cast<int> (list.size())) + (list.size() == 1 ? " TRACK" : " TRACKS") + "  " + dotChar() + "  click a row to use it as the collision reference",
                     { 12, 38, 238, 14 }, juce::Justification::centredLeft, 10.0f, Weight::semibold, ui, 7.0f, false, 0.04f);
            const float rowH = 56.0f;
            const int visible = 5;
            const int first = juce::jlimit (0, std::max (0, static_cast<int> (list.size()) - visible), scroll);
            for (int i = 0; i < visible && first + i < static_cast<int> (list.size()); ++i)
            {
                const auto& inst = list[static_cast<size_t> (first + i)];
                const juce::Rectangle<float> r (10.0f, 58.0f + static_cast<float> (i) * (rowH + 4.0f), W - 20.0f, rowH);
                const bool self = inst.id == selfId, ref = inst.id == refId;
                g.setColour (self ? colour::raised : colour::canvas);
                g.fillRoundedRectangle (r, 8.0f);
                g.setColour (ref ? colour::warning : (self ? hiStroke (on, colour::raised) : colour::line));
                g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, ref ? 1.6f : 1.0f);
                g.setColour (self ? hiFill (on) : colour::textDim);
                g.fillEllipse (r.getX() + 8.0f, r.getY() + 8.0f, 8.0f, 8.0f);
                g.setColour (colour::text);
                drawFit (g, juce::String::fromUTF8 (inst.label.c_str()) + (self ? " (this)" : ""), { r.getX() + 22.0f, r.getY() + 3.0f, r.getWidth() - 98.0f, 18.0f },
                         juce::Justification::centredLeft, 12.0f, Weight::semibold, ui, 7.5f);
                g.setColour (colour::textDim);
                drawFit (g, juce::String (inst.bandsInUse) + " bands" + (inst.active ? "" : "  bypassed"), { r.getX() + 22.0f, r.getY() + 20.0f, r.getWidth() - 98.0f, 14.0f },
                         juce::Justification::centredLeft, 10.0f, Weight::medium, ui, 7.0f);
                // mini curve
                juce::Path p;
                const float cx1 = r.getX() + 10.0f, cx2 = r.getRight() - 10.0f, cy = r.getBottom() - 11.0f, amp = 9.0f;
                const double rd = owner.rangeDb();
                for (int k = 0; k < kPts; ++k)
                {
                    const float x = cx1 + (cx2 - cx1) * static_cast<float> (k) / (kPts - 1);
                    const float y = cy - static_cast<float> (juce::jlimit (-1.0, 1.0, inst.curveDb[static_cast<size_t> (k)] / rd)) * amp;
                    if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                g.setColour (colour::line);
                g.drawLine (cx1, cy, cx2, cy, 1.0f);
                g.setColour (self ? hiStroke (on, colour::raised) : colour::textDim);
                g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                // collision badge against this instance's own post spectrum
                if (! self)
                {
                    std::array<float, kPts> c {};
                    fp::computeCollisions (owner.postDb.data(), inst.postSpectrumDb.data(), kPts, c.data());
                    float sum = 0.0f;
                    for (float v : c) sum += v;
                    if (sum / kPts > 0.06f)
                    {
                        const juce::Rectangle<float> badge (r.getRight() - 62.0f, r.getY() + 6.0f, 54.0f, 17.0f);
                        g.setColour (colour::warning);
                        g.fillRoundedRectangle (badge, 5.0f);
                        g.setColour (textOnColour (colour::warning));
                        drawFit (g, "MASK", badge, juce::Justification::centred, 10.0f, Weight::semibold, ui, 7.0f, false, 0.05f);
                    }
                }
                hits.push_back ({ hitRow + first + i, r });
            }
            if (list.empty())
            {
                g.setColour (colour::textDim);
                drawFit (g, "No other Mr. Fab-pi instances are open.", { 12, 70, 238, 20 }, juce::Justification::centredLeft, 12.0f, Weight::medium, ui, 8.0f);
            }
            if (static_cast<int> (list.size()) > visible)
            {
                paintButton (g, { 10, H - 34, 60, 24 }, "Up", false, false, hitScrollUp);
                paintButton (g, { 76, H - 34, 60, 24 }, "Down", false, false, hitScrollDown);
            }
        }

        void paintMatch (juce::Graphics& g)
        {
            const bool on = ! owner.bypassed;
            g.setColour (colour::textDim);
            drawFit (g, "Match this track to a reference spectrum with up to 24 bands.", { 12, 38, 238, 16 }, juce::Justification::centredLeft, 10.5f, Weight::medium, ui, 7.0f);
            paintButton (g, { 10, 60, 242, 28 }, learnIn ? "Learning input... click to stop (" + juce::String (inFrames) + ")" : (inFrames > 0 ? "Input learned. Click to learn again" : "1. Learn input (play the track)"), learnIn, false, hitLearnIn);
            const char* srcNames[] { "Saved reference", "Side-chain input", "Instance" };
            paintButton (g, { 10, 96, 242, 28 }, "2. Reference: " + juce::String (srcNames[refSource]), false, false, hitSource);
            if (refSource == 0)
            {
                g.setColour (colour::textDim);
                drawFit (g, owner.hasSavedRef ? "A saved reference is ready." : "No saved reference yet. Learn one and press Save.", { 12, 128, 238, 16 }, juce::Justification::centredLeft, 10.5f, Weight::medium, ui, 7.0f);
            }
            else
                paintButton (g, { 10, 130, 242, 28 }, learnRef ? "Learning reference... click to stop (" + juce::String (refFrames) + ")" : (refFrames > 0 ? "Reference learned. Click to learn again" : "Learn reference"), learnRef, false, hitLearnRef);
            g.setColour (colour::text);
            drawFit (g, "Number of bands", { 12, 170, 120, 22 }, juce::Justification::centredLeft, 12.0f, Weight::semibold, ui, 7.5f);
            paintButton (g, { 140, 170, 28, 24 }, minusChar(), false, false, hitBandsMinus);
            g.setColour (hiText (on, colour::panel));
            drawFit (g, juce::String (matchBands), { 170, 170, 34, 24 }, juce::Justification::centred, 14.0f, Weight::semibold, ui, 8.0f, true);
            paintButton (g, { 208, 170, 28, 24 }, "+", false, false, hitBandsPlus);
            paintButton (g, { 10, 204, 242, 30 }, "3. Match: write bands", false, false, hitMatch);
            paintButton (g, { 10, 242, 118, 26 }, "Save reference", false, false, hitSave);
            paintButton (g, { 134, 242, 118, 26 }, "Clear", false, false, hitClear);
            // difference preview
            const juce::Rectangle<float> pv (10.0f, 278.0f, 242.0f, 56.0f);
            g.setColour (colour::canvas);
            g.fillRoundedRectangle (pv, 8.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (pv.reduced (0.5f), 8.0f, 1.0f);
            g.drawLine (pv.getX() + 6.0f, pv.getCentreY(), pv.getRight() - 6.0f, pv.getCentreY(), 1.0f);
            if (inFrames > 0 && (refFrames > 0 || (refSource == 0 && owner.hasSavedRef)))
            {
                const auto& ref = refSource == 0 ? owner.savedRef : matchRef;
                juce::Path p;
                for (int k = 0; k < kPts; ++k)
                {
                    const float d = juce::jlimit (-18.0f, 18.0f, ref[static_cast<size_t> (k)] - matchIn[static_cast<size_t> (k)]);
                    const float x = pv.getX() + 6.0f + (pv.getWidth() - 12.0f) * static_cast<float> (k) / (kPts - 1);
                    const float y = pv.getCentreY() - d / 18.0f * (pv.getHeight() * 0.5f - 6.0f);
                    if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                g.setColour (hiStroke (on, colour::canvas));
                g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            else
            {
                g.setColour (colour::textDim);
                drawFit (g, note.isNotEmpty() ? note : juce::String ("Reference minus input appears here"), pv.reduced (8.0f, 0.0f), juce::Justification::centredLeft, 11.0f, Weight::medium, ui, 7.0f);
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
                scroll = juce::jlimit (0, std::max (0, static_cast<int> (list.size()) - 5), scroll + (w.deltaY > 0.0f ? -1 : 1));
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
                case hitScrollDown: scroll = std::min (std::max (0, static_cast<int> (list.size()) - 5), scroll + 1); break;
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
                            m.addItem (10 + static_cast<int> (i), "Instance: " + juce::String::fromUTF8 (list[i].label.c_str()), true, refSource == 2 && refId == list[i].id);
                    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe = juce::Component::SafePointer<SidePanel> (this)] (int r)
                    {
                        if (safe == nullptr || r == 0) return;
                        if (r == 1) safe->refSource = 0;
                        else if (r == 2) safe->refSource = 1;
                        else if (r >= 10 && static_cast<size_t> (r - 10) < safe->list.size()) { safe->refSource = 2; safe->refId = safe->list[static_cast<size_t> (r - 10)].id; }
                        safe->learnRef = false; safe->refFrames = 0;
                        safe->repaint();
                    });
                    return;
                }
                case hitBandsMinus: matchBands = std::max (1, matchBands - 1); break;
                case hitBandsPlus: matchBands = std::min (fp::bandCount, matchBands + 1); break;
                case hitSave:
                    if (refFrames > 0 && refSource != 0) { owner.savedRef = matchRef; owner.hasSavedRef = true; owner.storeState(); note = "Reference saved with this instance."; }
                    else note = "Learn a reference first.";
                    break;
                case hitClear:
                    owner.hasSavedRef = false; inFrames = refFrames = 0; learnIn = learnRef = false; matchIn.fill (-120.0f); matchRef.fill (-120.0f);
                    owner.storeState();
                    note = "Cleared.";
                    break;
                case hitMatch:
                {
                    const auto& ref = refSource == 0 ? owner.savedRef : matchRef;
                    if (inFrames == 0 || (refSource == 0 ? ! owner.hasSavedRef : refFrames == 0))
                    {
                        note = "Learn the input and a reference first.";
                        break;
                    }
                    const auto bands = fp::computeEqMatchBandsLog (matchIn.data(), ref.data(), kPts, matchBands);
                    if (bands.empty())
                    {
                        note = "The spectra already match closely.";
                        break;
                    }
                    owner.studio.checkpoint();
                    std::vector<std::pair<int, float>> changes;
                    size_t next = 0;
                    for (int b = 0; b < fp::bandCount && next < bands.size(); ++b)
                    {
                        if (owner.bandValue (b, fp::bEnabled) > 0.5f) continue;
                        const auto& m = bands[next++];
                        changes.push_back ({ fp::bandParam (b, fp::bShape), static_cast<float> (static_cast<int> (m.shape)) });
                        changes.push_back ({ fp::bandParam (b, fp::bFreq), static_cast<float> (m.freqHz) });
                        changes.push_back ({ fp::bandParam (b, fp::bGain), static_cast<float> (m.gainDb) });
                        changes.push_back ({ fp::bandParam (b, fp::bQ), static_cast<float> (m.q) });
                        changes.push_back ({ fp::bandParam (b, fp::bSlope), 12.0f });
                        changes.push_back ({ fp::bandParam (b, fp::bPlace), 0.0f });
                        changes.push_back ({ fp::bandParam (b, fp::bEnabled), 1.0f });
                    }
                    owner.setParams (changes, false);
                    note = juce::String (static_cast<int> (next)) + " bands written.";
                    owner.studio.setMessage ("Mr. Fab-pi EQ Match: " + note);
                    break;
                }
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
        preDb.fill (-120.0f); postDb.fill (-120.0f); scDb.fill (-120.0f);
        curveFreqs.resize (220);
        curveDb.assign (220, 0.0);
        for (size_t i = 0; i < curveFreqs.size(); ++i)
            curveFreqs[i] = 20.0 * std::pow (1000.0, static_cast<double> (i) / static_cast<double> (curveFreqs.size() - 1));

        {
            const auto env = juce::SystemStats::getEnvironmentVariable ("MS_REDUCED_MOTION", "0").trim().toLowerCase();
            reducedMotion = env == "1" || env == "true" || env == "yes";
        }

        using K = Btn::Kind;
        prevBtn = std::make_unique<Btn> (*this, K::prev, juce::String(), "Previous Mr. Fab-pi preset (sound settings only)");
        prevBtn->onClick = [this] { stepPreset (-1); };
        presetBtn = std::make_unique<Btn> (*this, K::field, "Init - Default", "Choose a Mr. Fab-pi preset: factory and your own. A * marks changed settings");
        presetBtn->onClick = [this] { showPresetMenu(); };
        nextBtn = std::make_unique<Btn> (*this, K::next, juce::String(), "Next Mr. Fab-pi preset (sound settings only)");
        nextBtn->onClick = [this] { stepPreset (1); };
        undoBtn = std::make_unique<Btn> (*this, K::chip, "Undo", "Undo the last edit");
        undoBtn->onClick = [this] { studio.undo(); };
        redoBtn = std::make_unique<Btn> (*this, K::chip, "Redo", "Redo the edit you undid");
        redoBtn->onClick = [this] { studio.redo(); };

        slotABtn = std::make_unique<Btn> (*this, K::compare, "A", "A / B compare: bank A");
        slotABtn->onClick = [this] { switchAbSlot (0); };
        slotBBtn = std::make_unique<Btn> (*this, K::compare, "B", "A / B compare: bank B");
        slotBBtn->onClick = [this] { switchAbSlot (1); };
        copyBtn = std::make_unique<Btn> (*this, K::compare, "A" + arrowChar() + "B", "Copy the active bank to the other bank");
        copyBtn->onClick = [this] { copyAbSlot(); };

        powerBtn = std::make_unique<Btn> (*this, K::power, "Active", "Active / Bypass: a click-free 10 ms true bypass aligned to the plug-in latency. Your settings are not changed", 8.0f);
        powerBtn->onClick = [this] { togglePower(); };

        sizeBtn = std::make_unique<Btn> (*this, K::chip, "Size 100%", "Window size 50% - 200%. Set Current Size as Default applies to new Mr. Fab-pi windows");
        sizeBtn->onClick = [this] { showScaleMenu (*sizeBtn); };
        helpBtn = std::make_unique<Btn> (*this, K::chip, "Help", "Open the Mr. Fab-pi walkthroughs");
        helpBtn->onClick = [this] { showHelp(); };
        fullBtn = std::make_unique<Btn> (*this, K::chip, "Full Screen", "Full Screen on or off (Esc leaves it)");
        fullBtn->onClick = [this] { toggleFullScreen(); };

        sketchBtn = std::make_unique<Btn> (*this, K::toggle, "EQ Sketch", "EQ Sketch: drag across the canvas to draw a curve; backtrack to erase, release to turn it into bands");
        sketchBtn->onClick = [this] { sketchMode = ! sketchMode; if (sketchMode) grabMode = false; sketchPts.clear(); syncControls(); };
        grabBtn = std::make_unique<Btn> (*this, K::toggle, "Grab", "Spectrum Grab: freezes the analyzer and marks its peaks; drag a peak to make a Bell band there");
        grabBtn->onClick = [this]
        {
            grabMode = ! grabMode;
            if (grabMode) sketchMode = false;
            frozenHots = hotSpots();
            setChoice (fp::analyzerFreezeIndex, grabMode ? 1.0f : 0.0f);
            syncControls();
        };
        pianoBtn = std::make_unique<Btn> (*this, K::toggle, "Piano", "Piano display A0 - C8: click a key to move the selected band to that note; dragging snaps to notes");
        pianoBtn->onClick = [this] { setChoice (fp::pianoVisibleIndex, param (fp::pianoVisibleIndex) >= 0.5f ? 0.0f : 1.0f); };
        modeBtn = std::make_unique<Btn> (*this, K::toggle, "Natural", "Processing mode: Zero Latency, Natural Phase or Linear Phase (and its resolution)");
        modeBtn->onClick = [this] { showModeMenu(); };
        instBtn = std::make_unique<Btn> (*this, K::toggle, "Instances", "Instance List: every Mr. Fab-pi in the session, with collision badges");
        instBtn->onClick = [this] { setInstanceListVisible (! showInstances); };
        analyzerBtn = std::make_unique<Btn> (*this, K::toggle, "Analyzer", "Analyzer: Pre, Post and Side-chain traces, resolution, tilt and Freeze");
        analyzerBtn->onClick = [this] { showAnalyzerMenu(); };
        charBtn = std::make_unique<Btn> (*this, K::toggle, "Clean", "Character: Clean, Subtle or Warm");
        charBtn->onClick = [this] { showCharacterMenu(); };
        outBtn = std::make_unique<Btn> (*this, K::toggle, "Output", "Output: Gain Scale, Auto Gain, output gain, pan and polarity");
        outBtn->onClick = [this] { showOutputMenu(); };
        matchBtn = std::make_unique<Btn> (*this, K::toggle, "EQ Match", "EQ Match: write bands that make this track's spectrum match a reference");
        matchBtn->onClick = [this] { setMatchPanelVisible (! showMatch); };
        midiBtn = std::make_unique<Btn> (*this, K::toggle, "MIDI Learn", "MIDI Learn: click a control, then move a controller to map it (Shift maps it to the active band)");
        midiBtn->onClick = [this] { midiLearn = ! midiLearn; armedParam = -1; syncControls(); };
        controlsBtn = std::make_unique<Btn> (*this, K::toggle, "All controls", "Open every parameter in a plain list");
        controlsBtn->onClick = [this] { showAllControls(); };

        for (auto* b : { prevBtn.get(), presetBtn.get(), nextBtn.get(), undoBtn.get(), redoBtn.get(), slotABtn.get(), slotBBtn.get(), copyBtn.get(), powerBtn.get(),
                         sizeBtn.get(), helpBtn.get(), fullBtn.get(), sketchBtn.get(), grabBtn.get(), pianoBtn.get(), modeBtn.get(), instBtn.get(), analyzerBtn.get(),
                         charBtn.get(), outBtn.get(), matchBtn.get(), midiBtn.get(), controlsBtn.get() })
            addAndMakeVisible (*b);

        pill = std::make_unique<Pill> (*this);
        addChildComponent (*pill);
        side = std::make_unique<SidePanel> (*this);
        addChildComponent (*side);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrFabPiView::~MrFabPiView()
    {
        stopTimer();
        studio.removeListener (this);
    }

    model::Effect* MrFabPiView::effect() { return studio.project().findEffect (effectId); }

    int MrFabPiView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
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
        std::vector<std::pair<std::string, float>> ids;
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
        if (std::fabs (param (index) - value) < 1.0e-6f)
            return;
        beginGesture (index, true);
        setParam (index, value, false);
        beginGesture (index, false);
    }

    void MrFabPiView::beginGesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp == nullptr)
            return;
        if (begin)
            studio.checkpoint();
        studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    void MrFabPiView::setReducedMotion (bool reduced) { reducedMotion = reduced; repaint(); }

    void MrFabPiView::setPreviewTelemetry (bool on)
    {
        previewActive = on;
        liveAudio = on;
        curveDirty = true;
        syncModel();
        repaint();
    }

    bool MrFabPiView::animating() const noexcept { return ! reducedMotion && ! previewActive && liveAudio && ! bypassed; }

    void MrFabPiView::selectBand (int band)
    {
        selBand = (band >= 0 && band < fp::bandCount && bandExists (band)) ? band : -1;
        layoutPill();
        repaint();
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
    // MIDI Learn
    void MrFabPiView::midiArm (int paramIndex)
    {
        armedParam = paramIndex;
        const auto* sp = specAt (paramIndex);
        studio.setMessage (juce::String ("Mr. Fab-pi MIDI Learn: move a controller to map ") + (sp != nullptr ? juce::String::fromUTF8 (sp->name) : juce::String ("the control")) + ".");
        repaint();
    }

    void MrFabPiView::midiStore()
    {
        juce::String text;
        for (const auto& [cc, idx] : midiMap)
        {
            if (const auto* sp = specAt (idx))
                text << juce::String (cc) << "=" << juce::String (sp->id) << ";";
        }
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
        const double n = value / 127.0;
        double v;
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
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size() || effect() == nullptr)
            return;
        const auto chosen = presetEntries[static_cast<size_t> (idx)];
        activePresetIndex = idx;
        lastLoadedPresetName = chosen.name;
        // A preset replaces every sound parameter (a missing one means its default, so old bands are cleared); it never
        // touches the Active state, the band solo, the analyzer freeze, the piano switch, the layout or the window size.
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
        }, true);
        selBand = -1;
        studio.setMessage ("Mr. Fab-pi preset: " + chosen.name);
    }

    void MrFabPiView::applyInit()
    {
        if (effect() == nullptr)
            return;
        activePresetIndex = -1;
        lastLoadedPresetName = "Init - Default";
        edit ([] (model::Effect& fx)
        {
            int i = 0;
            for (const auto& sp : fp::specs())
            {
                if (isSoundParam (i))
                    fx.params[sp.id] = sp.defaultValue;
                ++i;
            }
        }, true);
        selBand = -1;
        studio.setMessage ("Mr. Fab-pi: reset to Init - Default.");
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
        const int next = anchorIdx >= 0 ? (anchorIdx + delta + count) % count : (delta > 0 ? 0 : count - 1);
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
        menu.addItem (2, "Reset to Init - Default");
        menu.addItem (3, "Open preset browser...");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetBtn.get()),
                            [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1)
                                    safe->promptSaveUserPreset();
                                else if (result == 2)
                                    safe->applyInit();
                                else if (result == 3)
                                    EffectPresetView::open (safe->studio, safe->effectId, *safe->presetBtn);
                                else if (result >= 1000)
                                    safe->applyPresetByIndex (result - 1000);
                            });
    }

    void MrFabPiView::promptSaveUserPreset()
    {
        if (effect() == nullptr)
            return;
        auto* w = new juce::AlertWindow ("Save Mr. Fab-pi Preset", "Saves the current Mr. Fab-pi sound settings to your preset library.",
                                         juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("name", lastLoadedPresetName.isNotEmpty() ? (lastLoadedPresetName + " Custom") : juce::String ("My Fab-pi Curve"));
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrFabPiView> (this), w] (int result)
        {
            if (safe != nullptr && result == 1)
                safe->saveUserPreset (w->getTextEditorContents ("name"));
        }), true);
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
        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
        studio.setMessage ("Mr. Fab-pi: saved user preset " + name + ".");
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
                fx.params["active"] = 0.0f;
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

        // Saved EQ Match reference and MIDI Learn mappings travel with the effect's saved state.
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
            selBand = -1;
        curveDirty = true;
        captureActiveSlot();
        if (! presetsLoaded)
            reloadPresets();
        updatePresetLabel (live);
        syncModel();
        syncControls();
    }

    void MrFabPiView::syncModel()
    {
        if (! curveDirty || model == nullptr)
            return;
        curveDirty = false;
        for (size_t i = 0; i < values.size(); ++i)
            model->setParam (static_cast<int> (i), values[i]);
        fp::computeCurveDb (*model, curveFreqs.data(), static_cast<int> (curveFreqs.size()), kSr, curveDb.data(), -1);

        if (previewActive)
        {
            // Plausible spectra for screenshots and tests: a tilted noise floor with a few resonances.
            for (int k = 0; k < kPts; ++k)
            {
                const double f = fp::pointFrequency (k);
                const double lf = std::log2 (f / 1000.0);
                double pre = -33.0 - 0.6 * lf * lf + 5.5 * std::sin (k * 0.61) * 0.5;
                for (const double pk : { 235.0, 563.0, 1600.0, 3200.0 })
                    pre += 9.0 * std::exp (-std::pow (std::log2 (f / pk) / 0.09, 2.0));
                if (f > 9000.0) pre -= 5.0 * std::log2 (f / 9000.0);
                preDb[static_cast<size_t> (k)] = static_cast<float> (pre);
                scDb[static_cast<size_t> (k)] = static_cast<float> (pre - 14.0 + 7.0 * std::exp (-std::pow (std::log2 (f / 70.0) / 0.5, 2.0)));
                double eq = 0.0;
                const double pos = std::log (f / 20.0) / std::log (1000.0) * static_cast<double> (curveFreqs.size() - 1);
                const auto i0 = static_cast<size_t> (std::clamp (static_cast<int> (pos), 0, static_cast<int> (curveFreqs.size()) - 2));
                eq = curveDb[i0] + (curveDb[i0 + 1] - curveDb[i0]) * (pos - static_cast<double> (i0));
                postDb[static_cast<size_t> (k)] = static_cast<float> (pre + eq);
            }
            meterL = 0.62f; meterR = 0.58f; holdL = 0.74f; holdR = 0.7f;
            lastTel.peakL = 0.84f; lastTel.peakR = 0.8f;
        }
    }

    void MrFabPiView::syncControls()
    {
        if (modeBtn == nullptr)
            return;
        const int mode = juce::jlimit (0, 2, juce::roundToInt (param (fp::processingModeIndex)));
        const int res = juce::jlimit (0, 4, juce::roundToInt (param (fp::linearResolutionIndex)));
        modeBtn->setLabel (mode == 2 ? juce::String (kModeShort[2]) + " " + dotChar() + " " + kResNames[static_cast<size_t> (res)] : juce::String (kModeShort[static_cast<size_t> (mode)]));
        modeBtn->setOn (mode == 2);
        const int ch = juce::jlimit (0, 2, juce::roundToInt (param (fp::characterModeIndex)));
        charBtn->setLabel (kCharNames[static_cast<size_t> (ch)]);
        charBtn->setOn (ch > 0);
        {
            juce::String a;
            if (param (fp::analyzerPreIndex) >= 0.5f) a << "Pre";
            if (param (fp::analyzerPostIndex) >= 0.5f) a << (a.isEmpty() ? "" : "+") << "Post";
            if (param (fp::analyzerScIndex) >= 0.5f) a << (a.isEmpty() ? "" : "+") << "SC";
            analyzerBtn->setLabel (a.isEmpty() ? juce::String ("Analyzer off") : a);
            analyzerBtn->setOn (a.isNotEmpty());
        }
        {
            const int pct = juce::roundToInt (param (fp::gainScaleIndex) * 100.0f);
            const float db = param (fp::outputGainDbIndex);
            juce::String o = juce::String (pct) + "% " + dotChar() + " " + (db <= fp::silenceOutputDb ? juce::String (minusChar() + "inf") : formatDb (db)) + " dB";
            if (param (fp::autoGainIndex) >= 0.5f) o << " " << dotChar() << " Auto";
            if (param (fp::phaseInvertIndex) >= 0.5f) o << " " << dotChar() << " " << phaseChar();
            outBtn->setLabel (o);
            outBtn->setOn (pct != 100 || std::fabs (db) > 0.05f || param (fp::autoGainIndex) >= 0.5f || param (fp::phaseInvertIndex) >= 0.5f);
        }
        pianoBtn->setOn (param (fp::pianoVisibleIndex) >= 0.5f);
        sketchBtn->setOn (sketchMode);
        grabBtn->setOn (grabMode);
        instBtn->setOn (showInstances);
        matchBtn->setOn (showMatch);
        midiBtn->setOn (midiLearn);
        slotABtn->setOn (activeAbSlot == 0);
        slotBBtn->setOn (activeAbSlot == 1);
        copyBtn->setLabel (activeAbSlot == 0 ? "A" + arrowChar() + "B" : "B" + arrowChar() + "A");
        powerBtn->setOn (! bypassed);
        powerBtn->setTooltip (juce::String (bypassed ? "Bypassed" : "Active") + ". Click to switch. A click-free 10 ms true bypass aligned to the latency; settings are not changed.");
        undoBtn->dimmed = ! studio.canUndo();
        redoBtn->dimmed = ! studio.canRedo();
        undoBtn->repaint();
        redoBtn->repaint();

        const int pct = juce::roundToInt (currentScale() * 100.0f);
        sizeBtn->setLabel (isCompact() ? juce::String (pct) + "%" : "Size " + juce::String (pct) + "%");
        helpBtn->setLabel (isCompact() ? "?" : "Help");
        presetBtn->setLabel (presetLabel);
        layoutPill();
        repaint();
    }

    void MrFabPiView::timerCallback()
    {
        bool changed = false;
        if (const int ch = channel(); ch >= 0)
        {
            auto poll = [&] (int i)
            {
                const auto* sp = specAt (i);
                if (sp == nullptr) return;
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
                for (int off : { fp::bEnabled, fp::bFreq, fp::bGain, fp::bQ })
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
            const bool audible = have && std::max (tel.peakL, tel.peakR) > 1.0e-4f;
            const bool wasLive = liveAudio;
            liveAudio = audible;
            auto toLevel = [] (float linear)
            {
                const float db = 20.0f * std::log10 (std::max (1.0e-6f, std::isfinite (linear) ? linear : 0.0f));
                return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            };
            const float a = audible ? 0.5f : 0.2f;
            const float tl = audible ? toLevel (tel.rmsL) : 0.0f, tr = audible ? toLevel (tel.rmsR) : 0.0f;
            const float pl = audible ? toLevel (tel.peakL) : 0.0f, pr = audible ? toLevel (tel.peakR) : 0.0f;
            const float oldL = meterL, oldR = meterR;
            meterL += (tl - meterL) * a;
            meterR += (tr - meterR) * a;
            holdL = std::max (pl, holdL - 0.01f);
            holdR = std::max (pr, holdR - 0.01f);
            for (size_t k = 0; k < kPts; ++k)
            {
                const float target = have ? 0.0f : 0.0f;
                (void) target;
                preDb[k] += ((have ? tel.preSpectrumDb[k] : -120.0f) - preDb[k]) * 0.6f;
                postDb[k] += ((have ? tel.postSpectrumDb[k] : -120.0f) - postDb[k]) * 0.6f;
                scDb[k] += ((have ? tel.scSpectrumDb[k] : -120.0f) - scDb[k]) * 0.6f;
            }
            lastTel = tel;
            if (std::fabs (meterL - oldL) + std::fabs (meterR - oldR) > 0.002f || wasLive != liveAudio || audible)
                changed = true;
            if (changed || audible)
                repaint (map.rect (12.0f, 79.0f, 936.0f, 368.0f).expanded (2));
        }
        else if (changed)
            repaint();

        if ((showInstances || showMatch) && side != nullptr)
        {
            if (++sideTick % 8 == 0)
                side->refreshList();
            side->tick();
        }
    }

    void MrFabPiView::lookAndFeelChanged()
    {
        syncControls();
        repaint();
    }

    // -----------------------------------------------------------------------------------------
    // Menus and window
    void MrFabPiView::showScaleMenu (juce::Component& anchor)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int id = juce::roundToInt (pct * 100.0f);
            menu.addItem (id, juce::String (id) + "%", true, std::fabs (cur - pct) < 0.04f);
        }
        menu.addSeparator();
        menu.addItem (1000, "Full Screen");
        menu.addItem (1001, "Set Current Size as Default");
        menu.addItem (1002, "Reset Default Size");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&anchor),
                            [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1000)
                                    safe->toggleFullScreen();
                                else if (result == 1001)
                                {
                                    MrFabPiView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr. Fab-pi: saved " + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "% as the default size for new windows.");
                                }
                                else if (result == 1002)
                                {
                                    MrFabPiView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr. Fab-pi: default size for new windows reset to 100%. This window is unchanged.");
                                }
                                else if (result >= 50 && result <= 200 && safe->onScaleRequested)
                                    safe->onScaleRequested (static_cast<float> (result) / 100.0f);
                            });
    }

    void MrFabPiView::toggleFullScreen()
    {
        if (auto* top = getTopLevelComponent())
            if (auto* peer = top->getPeer())
                peer->setFullScreen (! peer->isFullScreen());
    }

    void MrFabPiView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-fab-pi");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr. Fab-pi: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)), std::max (240, std::min (640, area.getHeight() - 120)));

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr. Fab-pi - walkthroughs and tips";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = launchDialogOnActiveMonitor (o, this);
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

    void MrFabPiView::showAllControls()
    {
        if (rackWindow() != nullptr)
        {
            rackWindow()->toFront (true);
            return;
        }
        auto content = std::make_unique<Rack> (*this);
        content->setSize (520, 560);

        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr. Fab-pi " + dotChar() + " All controls (" + juce::String (fp::paramCount) + ")";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        rackWindow() = launchDialogOnActiveMonitor (o, this);
    }

    void MrFabPiView::showModeMenu()
    {
        juce::PopupMenu m;
        const int mode = juce::roundToInt (param (fp::processingModeIndex));
        const int res = juce::roundToInt (param (fp::linearResolutionIndex));
        m.addItem (1, "Zero Latency (0 samples, analog-matched magnitude)", true, mode == 0);
        m.addItem (2, "Natural Phase (16 samples, analog-matched magnitude and phase)", true, mode == 1);
        m.addItem (3, "Linear Phase", true, mode == 2);
        m.addSeparator();
        for (int r = 0; r < 5; ++r)
            m.addItem (11 + r, juce::String ("Linear resolution: ") + kResNames[static_cast<size_t> (r)] + " (" + juce::String (fp::linearPhaseLatencyAt441 (r)) + " samples at 44.1 kHz)"
                                   + (r >= 3 ? " - no dynamic or spectral bands" : ""), true, r == res);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (modeBtn.get()), [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int r)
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

    void MrFabPiView::showAnalyzerMenu()
    {
        juce::PopupMenu m;
        m.addItem (1, "Pre (input)", true, param (fp::analyzerPreIndex) >= 0.5f);
        m.addItem (2, "Post (output)", true, param (fp::analyzerPostIndex) >= 0.5f);
        m.addItem (3, "Side-chain", true, param (fp::analyzerScIndex) >= 0.5f);
        m.addSeparator();
        const int res = juce::roundToInt (param (fp::analyzerResIndex));
        for (int i = 0; i < 4; ++i) m.addItem (11 + i, "Resolution " + juce::String (1024 << i), true, i == res);
        m.addSeparator();
        const float tilt = param (fp::analyzerTiltIndex);
        const float tilts[] { 0.0f, 3.0f, 4.5f, 6.0f };
        for (int i = 0; i < 4; ++i) m.addItem (21 + i, "Tilt " + juce::String (tilts[i], 1) + " dB/oct", true, std::fabs (tilt - tilts[i]) < 0.05f);
        m.addSeparator();
        m.addItem (30, "Freeze", true, param (fp::analyzerFreezeIndex) >= 0.5f);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (analyzerBtn.get()), [safe = juce::Component::SafePointer<MrFabPiView> (this), tilts] (int r)
        {
            if (safe == nullptr || r == 0) return;
            auto flip = [&] (int idx) { safe->setChoice (idx, safe->param (idx) >= 0.5f ? 0.0f : 1.0f); };
            if (r == 1) flip (fp::analyzerPreIndex);
            else if (r == 2) flip (fp::analyzerPostIndex);
            else if (r == 3) flip (fp::analyzerScIndex);
            else if (r >= 11 && r <= 14) safe->setChoice (fp::analyzerResIndex, static_cast<float> (r - 11));
            else if (r >= 21 && r <= 24) safe->setChoice (fp::analyzerTiltIndex, tilts[r - 21]);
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
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (charBtn.get()), [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int r)
        {
            if (safe != nullptr && r > 0) safe->setChoice (fp::characterModeIndex, static_cast<float> (r - 1));
        });
    }

    void MrFabPiView::showOutputMenu()
    {
        juce::PopupMenu m;
        const float scale = param (fp::gainScaleIndex);
        for (const int pct : { 0, 50, 75, 100, 125, 150, 200 })
            m.addItem (1000 + pct, "Gain Scale " + juce::String (pct) + "%", true, std::abs (scale * 100.0f - static_cast<float> (pct)) < 0.6f);
        m.addSeparator();
        m.addItem (2, "Auto Gain (static makeup from the curve)", true, param (fp::autoGainIndex) >= 0.5f);
        m.addItem (3, "Phase Invert (" + phaseChar() + ")", true, param (fp::phaseInvertIndex) >= 0.5f);
        m.addSeparator();
        const int pm = juce::roundToInt (param (fp::outputPanModeIndex));
        m.addItem (11, "Pan mode: L/R", true, pm == 0);
        m.addItem (12, "Pan mode: M/S", true, pm == 1);
        m.addItem (13, "Pan centre", true, std::fabs (param (fp::outputPanIndex)) < 0.005f);
        m.addItem (14, "Pan " + minusChar() + "50%");
        m.addItem (15, "Pan +50%");
        m.addSeparator();
        const float outs[] { -96.0f, -12.0f, -6.0f, -3.0f, 0.0f, 3.0f, 6.0f, 12.0f };
        for (int i = 0; i < 8; ++i)
            m.addItem (100 + i, outs[i] <= -95.5f ? juce::String ("Output " + minusChar() + "inf") : "Output " + formatDb (outs[i]) + " dB", true, std::fabs (param (fp::outputGainDbIndex) - outs[i]) < 0.05f);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (outBtn.get()), [safe = juce::Component::SafePointer<MrFabPiView> (this), outs] (int r)
        {
            if (safe == nullptr || r == 0) return;
            if (r >= 1000) safe->setChoice (fp::gainScaleIndex, static_cast<float> (r - 1000) / 100.0f);
            else if (r == 2) safe->setChoice (fp::autoGainIndex, safe->param (fp::autoGainIndex) >= 0.5f ? 0.0f : 1.0f);
            else if (r == 3) safe->setChoice (fp::phaseInvertIndex, safe->param (fp::phaseInvertIndex) >= 0.5f ? 0.0f : 1.0f);
            else if (r == 11) safe->setChoice (fp::outputPanModeIndex, 0.0f);
            else if (r == 12) safe->setChoice (fp::outputPanModeIndex, 1.0f);
            else if (r == 13) safe->setChoice (fp::outputPanIndex, 0.0f);
            else if (r == 14) safe->setChoice (fp::outputPanIndex, -0.5f);
            else if (r == 15) safe->setChoice (fp::outputPanIndex, 0.5f);
            else if (r >= 100 && r < 108) safe->setChoice (fp::outputGainDbIndex, outs[r - 100]);
        });
    }

    void MrFabPiView::showRangeMenu()
    {
        juce::PopupMenu m;
        const int cur = juce::roundToInt (param (fp::displayRangeIndex));
        for (int i = 0; i < 4; ++i)
            m.addItem (1 + i, plusMinus() + juce::String (static_cast<int> (kRanges[static_cast<size_t> (i)])) + " dB" + (i < 2 ? "  (mastering)" : "  (mixing)"), true, i == cur);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe = juce::Component::SafePointer<MrFabPiView> (this)] (int r)
        {
            if (safe != nullptr && r > 0) safe->setChoice (fp::displayRangeIndex, static_cast<float> (r - 1));
        });
    }

    void MrFabPiView::showBandMenu (int band)
    {
        if (band < 0 || ! bandExists (band))
            return;
        selectBand (band);
        juce::PopupMenu m, shapes, places;
        const int shape = juce::roundToInt (bandValue (band, fp::bShape)), place = juce::roundToInt (bandValue (band, fp::bPlace));
        for (int i = 0; i < 10; ++i) shapes.addItem (100 + i, kShapeNames[static_cast<size_t> (i)], true, i == shape);
        for (int i = 0; i < 12; ++i) places.addItem (200 + i, kPlaceNames[static_cast<size_t> (i)], true, i == place);
        m.addSubMenu ("Shape", shapes);
        m.addSubMenu ("Placement", places);
        m.addSeparator();
        m.addItem (1, juce::roundToInt (bandValue (band, fp::bEnabled)) == 2 ? "Enable band" : "Bypass band");
        m.addItem (2, "Solo band", true, juce::roundToInt (param (fp::soloBandIndex)) == band);
        m.addItem (3, "Split into Mid and Side");
        m.addItem (4, "Dynamic: off", bandValue (band, fp::bDynRange) != 0.0f);
        m.addItem (5, "Delete band");
        m.showMenuAsync (juce::PopupMenu::Options(), [safe = juce::Component::SafePointer<MrFabPiView> (this), band] (int r)
        {
            if (safe == nullptr || r == 0) return;
            if (r >= 200) safe->setBandValue (band, fp::bPlace, static_cast<float> (r - 200), true);
            else if (r >= 100) safe->setBandValue (band, fp::bShape, static_cast<float> (r - 100), true);
            else if (r == 1) safe->setBandValue (band, fp::bEnabled, juce::roundToInt (safe->bandValue (band, fp::bEnabled)) == 2 ? 1.0f : 2.0f, true);
            else if (r == 2) safe->toggleSolo (band);
            else if (r == 3) safe->splitBand (band);
            else if (r == 4) safe->setBandValue (band, fp::bDynRange, 0.0f, true);
            else if (r == 5) safe->removeBand (band);
        });
    }

    // -----------------------------------------------------------------------------------------
    // Bands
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
            studio.setMessage ("Mr. Fab-pi: all 24 bands are in use.");
            return -1;
        }
        std::vector<std::pair<int, float>> ch {
            { fp::bandParam (b, fp::bShape), static_cast<float> (shape) },
            { fp::bandParam (b, fp::bFreq), static_cast<float> (juce::jlimit (10.0, 30000.0, snapFreq (freqHz))) },
            { fp::bandParam (b, fp::bGain), static_cast<float> (juce::jlimit (-30.0, 30.0, gainDb)) },
            { fp::bandParam (b, fp::bQ), 1.0f },
            { fp::bandParam (b, fp::bSlope), 12.0f },
            { fp::bandParam (b, fp::bPlace), 0.0f },
            { fp::bandParam (b, fp::bDynRange), 0.0f },
            { fp::bandParam (b, fp::bSpectral), 0.0f },
            { fp::bandParam (b, fp::bEnabled), 1.0f } };
        setParams (ch, checkpoint);
        selectBand (b);
        return b;
    }

    void MrFabPiView::removeBand (int band)
    {
        if (band < 0 || band >= fp::bandCount)
            return;
        std::vector<std::pair<int, float>> ch;
        for (int off = 0; off < fp::paramsPerBand; ++off)
            if (const auto* sp = specAt (fp::bandParam (band, off)))
                ch.push_back ({ fp::bandParam (band, off), sp->defaultValue });
        if (juce::roundToInt (param (fp::soloBandIndex)) == band)
            ch.push_back ({ fp::soloBandIndex, -1.0f });
        setParams (ch, true);
        if (selBand == band)
            selBand = -1;
        layoutPill();
        repaint();
    }

    void MrFabPiView::splitBand (int band)
    {
        const int dst = firstFreeBand();
        if (band < 0 || dst < 0)
        {
            studio.setMessage ("Mr. Fab-pi: no free band to split into.");
            return;
        }
        std::vector<std::pair<int, float>> ch;
        for (int off = 0; off < fp::paramsPerBand; ++off)
            ch.push_back ({ fp::bandParam (dst, off), bandValue (band, off) });
        ch.push_back ({ fp::bandParam (band, fp::bPlace), 3.0f });
        ch.push_back ({ fp::bandParam (dst, fp::bPlace), 4.0f });
        ch.push_back ({ fp::bandParam (dst, fp::bEnabled), 1.0f });
        setParams (ch, true);
        studio.setMessage ("Mr. Fab-pi: band " + juce::String (band + 1) + " is now Mid and band " + juce::String (dst + 1) + " is Side.");
        selectBand (band);
    }

    void MrFabPiView::toggleSolo (int band)
    {
        setChoice (fp::soloBandIndex, juce::roundToInt (param (fp::soloBandIndex)) == band ? -1.0f : static_cast<float> (band));
    }

    void MrFabPiView::commitSketch()
    {
        if (sketchPts.size() < 4)
        {
            sketchPts.clear();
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
        const auto bands = fp::computeEqMatchBandsLog (in.data(), ref.data(), kPts, 6);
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
            if (bandValue (b, fp::bEnabled) > 0.5f) continue;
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

    void MrFabPiView::commitGrab (const Hot& hot, double gainDb)
    {
        const int b = addBandAt (hot.hz, gainDb, true);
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
        const double midi = 69.0 + 12.0 * std::log2 (std::max (1.0, hz) / 440.0);
        return fp::noteFrequency (juce::roundToInt (midi));
    }

    void MrFabPiView::beginTextEntry (int band, int field, juce::Rectangle<int> where)
    {
        entry = std::make_unique<juce::TextEditor>();
        entry->setMultiLine (false);
        entry->setReturnKeyStartsNewLine (false);
        entry->setFont (monoFont (13.0f));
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
        entry->setTooltip (f == PF::freq ? "Type a frequency: 100, 1k, 2.5k, A4, C#3+13" : "Type a value and press Return");
        entry->onReturnKey = [this]
        {
            const juce::String s = entry != nullptr ? entry->getText().trim() : juce::String();
            const int b = entryBand;
            const auto fld = static_cast<PF> (entryField);
            bool ok = false;
            if (b >= 0 && s.isNotEmpty())
            {
                const std::string str = s.toStdString();
                const double d = juce::String (s).getDoubleValue();
                switch (fld)
                {
                    case PF::freq:
                        if (const auto hz = fp::parseFrequencyText (str)) { setBandValue (b, fp::bFreq, static_cast<float> (juce::jlimit (10.0, 30000.0, *hz)), true); ok = true; }
                        break;
                    case PF::gain: setBandValue (b, fp::bGain, static_cast<float> (d), true); ok = true; break;
                    case PF::q: setBandValue (b, fp::bQ, static_cast<float> (d), true); ok = true; break;
                    case PF::slope:
                        setBandValue (b, fp::bSlope, s.containsIgnoreCase ("brick") ? 97.0f : static_cast<float> (d), true);
                        ok = true;
                        break;
                    case PF::dynRange: setBandValue (b, fp::bDynRange, static_cast<float> (d), true); ok = true; break;
                    case PF::dynThresh: setBandValue (b, fp::bDynThresh, s.containsIgnoreCase ("auto") ? 1.0f : static_cast<float> (d), true); ok = true; break;
                    default: break;
                }
            }
            if (! ok)
                studio.setMessage ("Mr. Fab-pi: that is not a value I can read.");
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MrFabPiView> (this)] { if (safe != nullptr) safe->entry.reset(); });
        };
        entry->onEscapeKey = [this]
        {
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MrFabPiView> (this)] { if (safe != nullptr) safe->entry.reset(); });
        };
        entry->onFocusLost = entry->onEscapeKey;
        addAndMakeVisible (*entry);
        entry->setBounds (where.withHeight (std::max (22, where.getHeight())));
        entry->grabKeyboardFocus();
        entry->selectAll();
    }

    // -----------------------------------------------------------------------------------------
    // Geometry (design units)
    juce::Rectangle<float> MrFabPiView::plotRect() const noexcept { return { 24.0f, 91.0f, 870.0f, 344.0f }; }

    juce::Rectangle<float> MrFabPiView::gridRect() const noexcept
    {
        const auto p = plotRect();
        const bool piano = param (fp::pianoVisibleIndex) >= 0.5f;
        const float x1 = p.getX() + 46.0f, x2 = p.getRight() - 10.0f, y1 = p.getY() + 10.0f;
        const float y2 = piano ? p.getBottom() - 42.0f : p.getBottom() - 18.0f;
        return { x1, y1, x2 - x1, y2 - y1 };
    }

    juce::Rectangle<float> MrFabPiView::pianoRect() const noexcept
    {
        const auto g = gridRect();
        return { g.getX(), g.getBottom() + 17.0f, g.getWidth(), 22.0f };
    }

    juce::Rectangle<float> MrFabPiView::rangeRect() const noexcept
    {
        const auto g = gridRect();
        return { g.getRight() - 58.0f, g.getY() + 6.0f, 52.0f, 22.0f };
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
        return g.getY() + g.getHeight() * static_cast<float> (0.5 - juce::jlimit (-R * 1.5, R * 1.5, db) / (2.0 * R));
    }

    double MrFabPiView::yToDb (float y) const noexcept
    {
        const auto g = gridRect();
        const double R = rangeDb();
        return (0.5 - static_cast<double> ((y - g.getY()) / std::max (1.0f, g.getHeight()))) * 2.0 * R;
    }

    juce::Point<float> MrFabPiView::toDesign (juce::Point<float> d) const noexcept
    {
        return { (d.x - map.ox) / map.s, (d.y - map.oy) / map.s + map.yTop };
    }

    juce::Point<float> MrFabPiView::nodePosition (int band) const noexcept
    {
        const auto shape = static_cast<fp::Shape> (juce::jlimit (0, 9, juce::roundToInt (bandValue (band, fp::bShape))));
        const bool gains = shape == fp::Shape::bell || shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf
                           || shape == fp::Shape::tiltShelf || shape == fp::Shape::flatTilt;
        const double g = gains ? bandValue (band, fp::bGain) * param (fp::gainScaleIndex) : 0.0;
        return { freqToX (bandValue (band, fp::bFreq)), dbToY (g) };
    }

    int MrFabPiView::hitBand (juce::Point<float> p) const noexcept
    {
        int best = -1;
        float bestD = 11.5f;
        for (int b = 0; b < fp::bandCount; ++b)
        {
            if (! bandExists (b))
                continue;
            const float d = nodePosition (b).getDistanceFrom (p);
            if (d < bestD || (b == selBand && d < bestD + 2.0f))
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
        const bool show = selBand >= 0 && bandExists (selBand) && ! map.compact;
        pill->setVisible (show);
        if (! show)
            return;
        const auto g = gridRect();
        const auto n = nodePosition (selBand);
        const float x = juce::jlimit (g.getX(), g.getRight() - Pill::W, n.x - Pill::W * 0.5f);
        float y = n.y + 20.0f;
        if (y + Pill::H > g.getBottom() - 2.0f)
            y = n.y - 20.0f - Pill::H;
        y = juce::jlimit (g.getY() + 2.0f, g.getBottom() - Pill::H - 2.0f, y);
        pill->ui = map.s;
        pill->setBounds (map.rect (x, y, Pill::W, Pill::H));
        pill->toFront (false);
        if (resizeHandle != nullptr)
            resizeHandle->toFront (false);
        pill->repaint();
    }

    void MrFabPiView::layoutAll()
    {
        const float W = static_cast<float> (getWidth()), H = static_cast<float> (getHeight());
        const float s = currentScale();
        const bool compact = scaleIsCompact (s);

        map = {};
        map.compact = compact;
        if (! compact)
        {
            map.s = s;
            map.ox = (W - static_cast<float> (baseWidth) * s) * 0.5f;
            map.oy = std::max (0.0f, (H - static_cast<float> (baseHeight) * s) * 0.5f);
            map.yTop = 0.0f;
            map.headerH = juce::roundToInt (79.0f * s);
        }
        else
        {
            const float bodyH = H - static_cast<float> (compactHeaderPx);
            const float bodyDesign = static_cast<float> (baseHeight - 79);
            const float cs = std::max (0.3f, std::min (W / static_cast<float> (baseWidth), bodyH / bodyDesign));
            map.s = cs;
            map.ox = (W - static_cast<float> (baseWidth) * cs) * 0.5f;
            map.yTop = 79.0f;
            map.oy = static_cast<float> (compactHeaderPx) + std::max (0.0f, (bodyH - bodyDesign * cs) * 0.5f);
            map.headerH = compactHeaderPx;
        }

        std::vector<Btn*> all { prevBtn.get(), presetBtn.get(), nextBtn.get(), undoBtn.get(), redoBtn.get(), slotABtn.get(), slotBBtn.get(), copyBtn.get(), powerBtn.get(),
                                sizeBtn.get(), helpBtn.get(), fullBtn.get(), sketchBtn.get(), grabBtn.get(), pianoBtn.get(), modeBtn.get(), instBtn.get(),
                                analyzerBtn.get(), charBtn.get(), outBtn.get(), matchBtn.get(), midiBtn.get(), controlsBtn.get() };
        for (auto* b : all)
            b->ui = map.s;

        if (! compact)
        {
            fullBtn->setVisible (true);
            prevBtn->setBounds (map.rect (267.0f, 20.0f, 34.0f, 40.0f));
            presetBtn->setBounds (map.rect (305.0f, 20.0f, 240.0f, 40.0f));
            nextBtn->setBounds (map.rect (549.0f, 20.0f, 34.0f, 40.0f));
            undoBtn->setBounds (map.rect (591.0f, 23.0f, 40.0f, 34.0f));
            redoBtn->setBounds (map.rect (635.0f, 23.0f, 40.0f, 34.0f));
            slotABtn->setBounds (map.rect (686.0f, 23.0f, 36.0f, 34.0f));
            slotBBtn->setBounds (map.rect (726.0f, 23.0f, 36.0f, 34.0f));
            copyBtn->setBounds (map.rect (766.0f, 23.0f, 54.0f, 34.0f));
            powerBtn->setBounds (map.rect (838.0f, 20.0f, 99.0f, 40.0f));
            sizeBtn->setBounds (map.rect (838.0f, 62.0f, 58.0f, 16.0f));
            helpBtn->setBounds (map.rect (900.0f, 62.0f, 37.0f, 16.0f));
            fullBtn->setBounds (map.rect (686.0f, 62.0f, 134.0f, 16.0f));
            for (auto* b : { sizeBtn.get(), helpBtn.get(), fullBtn.get(), undoBtn.get(), redoBtn.get() })
                b->minPx = 8.0f;
        }
        else
        {
            fullBtn->setVisible (false);
            const int y = 4, h = 22;
            int x = 24;
            auto put = [&] (Btn& b, int w) { b.ui = 0.8f; b.setBounds (x, y, w, h); x += w + 4; };
            put (*prevBtn, 22);
            put (*presetBtn, std::max (60, getWidth() - x - 330));
            put (*nextBtn, 22);
            put (*undoBtn, 30);
            put (*redoBtn, 30);
            put (*slotABtn, 22);
            put (*slotBBtn, 22);
            put (*copyBtn, 38);
            put (*powerBtn, 64);
            put (*sizeBtn, 46);
            put (*helpBtn, 22);
            for (auto* b : { sizeBtn.get(), helpBtn.get(), undoBtn.get(), redoBtn.get() })
                b->minPx = 8.0f;
        }

        struct Slot { Btn* b; float w; };
        const std::array<Slot, 11> footer {{ { sketchBtn.get(), 62.0f }, { grabBtn.get(), 46.0f }, { pianoBtn.get(), 50.0f }, { modeBtn.get(), 110.0f }, { instBtn.get(), 74.0f },
                                             { analyzerBtn.get(), 92.0f }, { charBtn.get(), 66.0f }, { outBtn.get(), 150.0f }, { matchBtn.get(), 68.0f },
                                             { midiBtn.get(), 66.0f }, { controlsBtn.get(), 84.0f } }};
        float fx = 20.0f;
        for (const auto& sl : footer)
        {
            sl.b->setBounds (map.rect (fx, 460.0f, sl.w, 34.0f));
            sl.b->minPx = 7.5f;
            fx += sl.w + 4.0f;
        }
        for (auto* b : { slotABtn.get(), slotBBtn.get(), copyBtn.get() })
            b->minPx = 8.0f;

        if (side != nullptr)
        {
            side->ui = map.s;
            side->setBounds (map.rect (plotRect().getX(), plotRect().getY(), SidePanel::W, SidePanel::H));
            side->setVisible ((showInstances || showMatch) && ! compact);
            side->toFront (false);
        }
        layoutPill();

        if (resizeHandle != nullptr)
        {
            const int grip = std::max (24, juce::roundToInt (18.0f * s));
            resizeHandle->setBounds (getWidth() - grip, getHeight() - grip, grip, grip);
            resizeHandle->toFront (false);
        }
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
        const auto bg = colour::panel;
        g.setColour (hiStroke (on, bg));
        if (! map.compact)
        {
            const std::array<float, 5> hs { 9.0f, 20.0f, 31.0f, 15.0f, 7.0f };
            for (size_t i = 0; i < hs.size(); ++i)
                g.drawLine (28.0f + static_cast<float> (i) * 5.0f, 40.0f - hs[i] * 0.5f, 28.0f + static_cast<float> (i) * 5.0f, 40.0f + hs[i] * 0.5f, 3.1f);
            g.setColour (colour::text);
            drawFit (g, "Mr. Fab-pi", { 65.0f, 12.0f, 196.0f, 28.0f }, juce::Justification::centredLeft, 22.0f, Weight::semibold, map.s, 10.0f, false, -0.03f);
            g.setColour (readableOn (bg));
            drawFit (g, "24-Band Mastering & Spectral Equalizer", { 65.0f, 43.0f, 196.0f, 18.0f }, juce::Justification::centredLeft, 13.0f, Weight::medium, map.s, 8.0f);
        }
        else
        {
            const std::array<float, 5> hs { 5.0f, 11.0f, 16.0f, 8.0f, 4.0f };
            for (size_t i = 0; i < hs.size(); ++i)
            {
                const float x = 5.0f + static_cast<float> (i) * 3.4f;
                g.drawLine (x, 15.0f - hs[i] * 0.5f, x, 15.0f + hs[i] * 0.5f, 2.0f);
            }
        }
    }

    void MrFabPiView::paintSpectrum (juce::Graphics& g, juce::Rectangle<float> grid)
    {
        const bool on = ! bypassed;
        const float gy2 = grid.getBottom(), gh = grid.getHeight();
        auto specY = [&] (float db) { return gy2 - juce::jlimit (0.0f, 1.0f, (db + 100.0f) / 85.0f) * gh; };
        auto trace = [&] (const std::array<float, kPts>& a, bool closed)
        {
            juce::Path p;
            for (int k = 0; k < kPts; ++k)
            {
                const float x = freqToX (fp::pointFrequency (k));
                const float y = specY (a[static_cast<size_t> (k)]);
                if (k == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
            }
            if (closed)
            {
                p.lineTo (freqToX (20000.0), gy2);
                p.lineTo (freqToX (20.0), gy2);
                p.closeSubPath();
            }
            return p;
        };
        const bool anyPre = param (fp::analyzerPreIndex) >= 0.5f, anyPost = param (fp::analyzerPostIndex) >= 0.5f, anySc = param (fp::analyzerScIndex) >= 0.5f;
        if (anyPre)
        {
            g.setColour (colour::lineStrong.withAlpha (0.35f));
            g.fillPath (trace (preDb, true));
            g.setColour (colour::textDim.withAlpha (0.55f));
            g.strokePath (trace (preDb, false), juce::PathStrokeType (1.2f));
        }
        if (anyPost)
        {
            g.setColour (hiFill (on).withAlpha (0.20f));
            g.fillPath (trace (postDb, true));
            g.setColour (hiStroke (on, colour::canvas).withAlpha (0.85f));
            g.strokePath (trace (postDb, false), juce::PathStrokeType (1.3f));
        }
        if (anySc)
        {
            g.setColour (colour::warning.withAlpha (0.9f));
            g.strokePath (trace (scDb, false), juce::PathStrokeType (1.3f));
        }
        if (side != nullptr && side->collisionOn)
        {
            for (int k = 0; k < kPts - 1; ++k)
            {
                const float c = side->collision[static_cast<size_t> (k)];
                if (c < 0.12f) continue;
                const float x1 = freqToX (fp::pointFrequency (k)), x2 = freqToX (fp::pointFrequency (k + 1));
                g.setColour (colour::warning.withAlpha (0.10f + 0.28f * c));
                g.fillRect (x1, grid.getY(), std::max (1.0f, x2 - x1), gh);
            }
        }
    }

    void MrFabPiView::paintCurves (juce::Graphics& g, juce::Rectangle<float> grid)
    {
        const bool on = ! bypassed;
        const float y0 = dbToY (0.0);
        juce::Path curve, fill;
        for (size_t i = 0; i < curveFreqs.size(); ++i)
        {
            const float x = freqToX (curveFreqs[i]);
            const float y = dbToY (curveDb[i]);
            if (i == 0) { curve.startNewSubPath (x, y); fill.startNewSubPath (x, y0); fill.lineTo (x, y); }
            else { curve.lineTo (x, y); fill.lineTo (x, y); }
        }
        fill.lineTo (freqToX (curveFreqs.back()), y0);
        fill.closeSubPath();
        g.setColour (hiFill (on).withAlpha (0.14f));
        g.fillPath (fill);

        if (selBand >= 0 && bandExists (selBand) && model != nullptr)
        {
            juce::Path bp, bf;
            for (size_t i = 0; i < curveFreqs.size(); ++i)
            {
                const float x = freqToX (curveFreqs[i]);
                const float y = dbToY (fp::evaluateBandMagnitudeDb (*model, selBand, curveFreqs[i], kSr));
                if (i == 0) { bp.startNewSubPath (x, y); bf.startNewSubPath (x, y0); bf.lineTo (x, y); }
                else { bp.lineTo (x, y); bf.lineTo (x, y); }
            }
            bf.lineTo (freqToX (curveFreqs.back()), y0);
            bf.closeSubPath();
            const auto bc = contentOn (bandColour (selBand % 7), colour::canvas);
            g.setColour (bc.withAlpha (0.20f));
            g.fillPath (bf);
            g.setColour (bc.withAlpha (0.9f));
            g.strokePath (bp, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (hiStroke (on, colour::canvas));
        g.strokePath (curve, juce::PathStrokeType (2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        (void) grid;
    }

    void MrFabPiView::paintNodes (juce::Graphics& g, juce::Rectangle<float> grid)
    {
        for (int b = 0; b < fp::bandCount; ++b)
        {
            if (! bandExists (b))
                continue;
            const auto pos = nodePosition (b);
            if (pos.x < grid.getX() - 1.0f || pos.x > grid.getRight() + 1.0f)
                continue;
            const bool bypassedBand = juce::roundToInt (bandValue (b, fp::bEnabled)) == 2;
            const bool sel = b == selBand, hot = b == hoverBand;
            const auto col = bandColour (b % 7);
            const float r = sel ? 10.0f : 9.0f;
            // live dynamic position
            const float dyn = lastTel.bandDynGainDb[static_cast<size_t> (b)];
            if (std::fabs (dyn) > 0.05f)
            {
                const float dy = dbToY (static_cast<double> (bandValue (b, fp::bGain) * param (fp::gainScaleIndex) + dyn));
                g.setColour (contentOn (col, colour::canvas));
                g.drawLine (pos.x, pos.y, pos.x, dy, 1.0f);
                g.drawEllipse (pos.x - 4.0f, dy - 4.0f, 8.0f, 8.0f, 1.5f);
            }
            if (bandValue (b, fp::bDynRange) != 0.0f || bandValue (b, fp::bSpectral) > 0.5f)
            {
                g.setColour (contentOn (col, colour::canvas));
                g.drawEllipse (pos.x - r - 3.5f, pos.y - r - 3.5f, 2.0f * (r + 3.5f), 2.0f * (r + 3.5f), bandValue (b, fp::bSpectral) > 0.5f ? 2.2f : 1.0f);
            }
            if (bypassedBand)
            {
                g.setColour (colour::canvas);
                g.fillEllipse (pos.x - r, pos.y - r, 2.0f * r, 2.0f * r);
                g.setColour (colour::textDim);
                g.drawEllipse (pos.x - r + 1.0f, pos.y - r + 1.0f, 2.0f * r - 2.0f, 2.0f * r - 2.0f, 1.5f);
                g.setColour (readableOn (colour::canvas));
            }
            else
            {
                g.setColour (col);
                g.fillEllipse (pos.x - r, pos.y - r, 2.0f * r, 2.0f * r);
                g.setColour (textOnColour (col));
            }
            drawFit (g, juce::String (b + 1), { pos.x - r, pos.y - r, 2.0f * r, 2.0f * r }, juce::Justification::centred, 10.5f, Weight::semibold, map.s, 6.0f, true);
            if (sel || hot)
            {
                g.setColour (sel ? colour::text : colour::lineStrong);
                g.drawEllipse (pos.x - r - 2.0f, pos.y - r - 2.0f, 2.0f * r + 4.0f, 2.0f * r + 4.0f, sel ? 2.0f : 1.2f);
            }
            if (midiLearn && armedParam >= 0 && armedParam >= fp::globalParamCount && (armedParam - fp::globalParamCount) / fp::paramsPerBand == b)
            {
                g.setColour (colour::warning);
                g.drawEllipse (pos.x - r - 5.0f, pos.y - r - 5.0f, 2.0f * r + 10.0f, 2.0f * r + 10.0f, 2.0f);
            }
        }
    }

    void MrFabPiView::paintPiano (juce::Graphics& g, juce::Rectangle<float> strip)
    {
        const double halfStep = std::pow (2.0, 1.0 / 24.0);
        const double selHz = selBand >= 0 ? static_cast<double> (bandValue (selBand, fp::bFreq)) : 0.0;
        for (int note = 21; note <= 108; ++note)
        {
            const double f = fp::noteFrequency (note);
            const float x1 = freqToX (f / halfStep), x2 = freqToX (f * halfStep);
            const int semi = note % 12;
            const bool black = semi == 1 || semi == 3 || semi == 6 || semi == 8 || semi == 10;
            const juce::Rectangle<float> k (x1, strip.getY(), std::max (1.0f, x2 - x1), strip.getHeight());
            g.setColour (colour::pianoWhite);
            g.fillRect (k.withTrimmedRight (0.5f));
            if (black)
            {
                g.setColour (colour::pianoBlack);
                g.fillRect (k.withHeight (strip.getHeight() * 0.58f).withTrimmedRight (0.5f));
            }
            if (selHz > 0.0 && selHz >= f / halfStep && selHz < f * halfStep)
            {
                g.setColour (colour::accent);
                g.drawRect (k.expanded (0.0f, 0.5f), 1.6f);
            }
        }
        g.setColour (colour::lineStrong);
        g.drawRect (strip, 1.0f);
        g.setColour (colour::pianoBlack);
        for (int oct = 1; oct <= 8; ++oct)
        {
            const double f = fp::noteFrequency (12 * (oct + 1));
            g.setFont (monoFont (7.0f));
            g.drawText ("C" + juce::String (oct), juce::Rectangle<float> (freqToX (f / halfStep) - 2.0f, strip.getBottom() - 8.0f, 16.0f, 8.0f), juce::Justification::centredLeft, false);
        }
        if (selBand >= 0 && selHz > 0.0)
        {
            int cents = 0;
            const auto name = fp::noteNameForFrequency (selHz, &cents);
            g.setColour (readableOn (colour::canvas));
            drawFit (g, juce::String (name) + (cents != 0 ? juce::String (cents > 0 ? "+" : "") + juce::String (cents) : juce::String()), { strip.getRight() - 70.0f, strip.getY() - 14.0f, 70.0f, 13.0f },
                     juce::Justification::centredRight, 10.0f, Weight::semibold, map.s, 7.0f, true);
        }
    }

    void MrFabPiView::paintMeter (juce::Graphics& g, juce::Rectangle<float> m)
    {
        const bool on = ! bypassed;
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (m, 9.0f);
        g.setColour (colour::line);
        g.drawRoundedRectangle (m.reduced (0.5f), 9.0f, 1.0f);
        const float peakLin = std::max (lastTel.peakL, lastTel.peakR);
        const float peakDb = 20.0f * std::log10 (std::max (1.0e-6f, peakLin));
        g.setColour (hiText (on, colour::canvas));
        drawFit (g, peakLin > 1.0e-4f ? juce::String (peakDb, 1).replace ("-", minusChar()) : juce::String ("--"), { m.getX(), m.getY() + 5.0f, m.getWidth(), 16.0f },
                 juce::Justification::centred, 10.5f, Weight::semibold, map.s, 7.0f, true);
        const float by = m.getY() + 26.0f, bh = m.getHeight() - 36.0f;
        const float lv[2] { meterL, meterR }, hv[2] { holdL, holdR };
        for (int c = 0; c < 2; ++c)
        {
            const juce::Rectangle<float> bar (m.getX() + 6.0f + static_cast<float> (c) * 12.5f, by, 10.0f, bh);
            g.setColour (colour::meterTrack);
            g.fillRoundedRectangle (bar, 2.0f);
            const float h = bh * juce::jlimit (0.0f, 1.0f, lv[c]);
            if (h > 0.5f)
            {
                juce::ColourGradient grad (colour::meterLow, 0.0f, bar.getBottom(), colour::meterHigh, 0.0f, bar.getY(), false);
                grad.addColour (0.7, colour::meterMid);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (bar.withTrimmedTop (bh - h), 2.0f);
            }
            if (hv[c] > 0.01f)
            {
                g.setColour (colour::text);
                g.fillRect (bar.getX(), bar.getBottom() - bh * juce::jlimit (0.0f, 1.0f, hv[c]) - 1.0f, bar.getWidth(), 2.0f);
            }
        }
    }

    void MrFabPiView::paintCanvas (juce::Graphics& g, juce::Rectangle<float> plot)
    {
        const bool on = ! bypassed;
        const auto grid = gridRect();
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (plot, 9.0f);
        g.setColour (colour::line);
        g.drawRoundedRectangle (plot.reduced (0.5f), 9.0f, 1.0f);

        // dB grid
        const double R = rangeDb();
        const double stepDb = R / 3.0;
        g.setFont (monoFont (10.0f));
        for (int i = -3; i <= 3; ++i)
        {
            const float y = dbToY (i * stepDb);
            g.setColour (i == 0 ? colour::lineStrong : colour::line);
            g.drawLine (grid.getX(), y, grid.getRight(), y, i == 0 ? 1.4f : 1.0f);
            g.setColour (readableOn (colour::canvas));
            drawFit (g, (i == 0 ? juce::String ("0") : formatDb (i * stepDb, R <= 6.0 ? 1 : 0)), { plot.getX() + 2.0f, y - 7.0f, 42.0f, 14.0f }, juce::Justification::centredRight, 10.0f, Weight::medium, map.s, 7.0f, true);
        }
        // frequency grid
        const std::array<double, 10> fl { 20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 };
        for (const double f : fl)
        {
            const float x = freqToX (f);
            g.setColour (colour::line);
            g.drawLine (x, grid.getY(), x, grid.getBottom(), 1.0f);
            g.setColour (readableOn (colour::canvas));
            drawFit (g, f >= 1000.0 ? juce::String (f / 1000.0, f >= 10000.0 ? 0 : 0) + "k" : juce::String (static_cast<int> (f)), { x - 22.0f, grid.getBottom() + 2.0f, 44.0f, 13.0f },
                     juce::Justification::centred, 10.0f, Weight::medium, map.s, 7.0f, true);
        }

        g.saveState();
        g.reduceClipRegion (grid.expanded (0.0f, 1.0f).toNearestInt());
        paintSpectrum (g, grid);
        paintCurves (g, grid);
        g.restoreState();

        // Spectrum Grab markers
        if (grabMode)
        {
            const auto hots = frozenHots.empty() ? hotSpots() : frozenHots;
            for (const auto& h : hots)
            {
                const float x = freqToX (h.hz);
                g.setColour (colour::warning);
                juce::Path tri;
                tri.addTriangle (x - 5.0f, grid.getY() + 3.0f, x + 5.0f, grid.getY() + 3.0f, x, grid.getY() + 11.0f);
                g.fillPath (tri);
                g.drawLine (x, grid.getY() + 11.0f, x, grid.getBottom(), 1.0f);
                g.setColour (textOnColour (colour::warning));
                const juce::Rectangle<float> tag (x - 22.0f, grid.getY() + 12.0f, 44.0f, 14.0f);
                g.setColour (colour::warning);
                g.fillRoundedRectangle (tag, 4.0f);
                g.setColour (textOnColour (colour::warning));
                drawFit (g, formatHz (h.hz), tag, juce::Justification::centred, 10.0f, Weight::semibold, map.s, 7.0f, true);
            }
        }

        paintNodes (g, grid);

        // EQ Sketch trail
        if (sketchPts.size() > 1)
        {
            juce::Path p;
            for (size_t i = 0; i < sketchPts.size(); ++i)
                if (i == 0) p.startNewSubPath (sketchPts[i]); else p.lineTo (sketchPts[i]);
            g.setColour (accentOn (colour::canvas, 3.0));
            g.strokePath (p, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        if (sketchMode)
        {
            g.setColour (hiText (on, colour::canvas));
            drawFit (g, "EQ SKETCH: drag left to right, backtrack to erase, release to commit", { grid.getX() + 8.0f, grid.getY() + 4.0f, 420.0f, 16.0f }, juce::Justification::centredLeft, 11.0f, Weight::semibold, map.s, 7.5f, false, 0.03f);
        }
        else if (grabMode)
        {
            g.setColour (hiText (on, colour::canvas));
            drawFit (g, "SPECTRUM GRAB (frozen): drag a flagged peak to make a Bell band", { grid.getX() + 8.0f, grid.getY() + 4.0f, 420.0f, 16.0f }, juce::Justification::centredLeft, 11.0f, Weight::semibold, map.s, 7.5f, false, 0.03f);
        }
        else if (param (fp::analyzerFreezeIndex) >= 0.5f)
        {
            g.setColour (hiText (on, colour::canvas));
            drawFit (g, "ANALYZER FROZEN", { grid.getX() + 8.0f, grid.getY() + 4.0f, 200.0f, 16.0f }, juce::Justification::centredLeft, 11.0f, Weight::semibold, map.s, 7.5f, false, 0.05f);
        }
        if (midiLearn)
        {
            g.setColour (colour::warning);
            drawFit (g, armedParam >= 0 ? "MIDI LEARN: move a controller now" : "MIDI LEARN: click a band or an inspector control", { grid.getX() + 8.0f, grid.getY() + 22.0f, 360.0f, 16.0f }, juce::Justification::centredLeft, 11.0f, Weight::semibold, map.s, 7.5f, false, 0.03f);
        }

        // Display range pill
        {
            const auto rr = rangeRect();
            g.setColour (colour::raised);
            g.fillRoundedRectangle (rr, 6.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (rr.reduced (0.5f), 6.0f, 1.0f);
            g.setColour (hiText (on, colour::raised));
            drawFit (g, plusMinus() + juce::String (static_cast<int> (R)) + " dB", rr, juce::Justification::centred, 11.0f, Weight::semibold, map.s, 7.0f, true);
        }

        if (param (fp::pianoVisibleIndex) >= 0.5f)
            paintPiano (g, pianoRect());

        // The latency readout and the status line
        {
            g.setColour (readableOn (colour::canvas));
            const int lat = lastTel.latencySamples;
            const auto status = juce::String (lastTel.dynDisabledByResolution ? "Dynamic and spectral bands rest at this resolution   " : "")
                                + (lat > 0 ? juce::String (lat) + " samples" : juce::String ("0 samples"));
            drawFit (g, status, { grid.getX() + 200.0f, grid.getBottom() + 2.0f, grid.getWidth() - 400.0f, 13.0f }, juce::Justification::centredRight, 10.0f, Weight::medium, map.s, 7.0f);
        }
    }

    void MrFabPiView::paintBody (juce::Graphics& g)
    {
        g.setColour (colour::raised);
        g.fillRoundedRectangle (12.0f, 79.0f, 936.0f, 368.0f, 12.0f);
        paintCanvas (g, plotRect());
        paintMeter (g, { 902.0f, 91.0f, 34.0f, 344.0f });
        g.setColour (readableOn (colour::panel));
        drawFit (g, "Mastering " + dotChar() + " Native", { 826.0f, 466.0f, 110.0f, 22.0f }, juce::Justification::centredRight, 12.0f, Weight::medium, map.s, 7.0f);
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
            g.fillRoundedRectangle (1.0f, 1.0f, 958.0f, static_cast<float> (baseHeight) - 2.0f, 19.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (1.5f, 1.5f, 957.0f, static_cast<float> (baseHeight) - 3.0f, 19.0f, 1.0f);
            paintHeader (g);
            paintBody (g);
            g.restoreState();
        }
        else
        {
            g.setColour (colour::panel);
            g.fillRoundedRectangle (0.5f, 0.5f, W - 1.0f, H - 1.0f, 10.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (0.5f, 0.5f, W - 1.0f, H - 1.0f, 10.0f, 1.0f);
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
        const int hb = gridRect().expanded (6.0f).contains (p) ? hitBand (p) : -1;
        if (hb != hoverBand)
        {
            hoverBand = hb;
            repaint (map.rect (24.0f, 91.0f, 870.0f, 344.0f));
        }
        setMouseCursor (hb >= 0 ? juce::MouseCursor::PointingHandCursor
                                : (sketchMode ? juce::MouseCursor::CrosshairCursor : juce::MouseCursor::NormalCursor));
    }

    void MrFabPiView::mouseExit (const juce::MouseEvent&)
    {
        if (hoverBand != -1)
        {
            hoverBand = -1;
            repaint();
        }
    }

    void MrFabPiView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        const auto p = toDesign (e.position);
        const auto grid = gridRect();
        if (e.mods.isPopupMenu())
        {
            if (grid.contains (p))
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
                (void) addBandAt (hz, 0.0, true);
            return;
        }
        if (rangeRect().contains (p))
        {
            showRangeMenu();
            return;
        }
        if (! grid.expanded (8.0f).contains (p))
            return;

        if (sketchMode)
        {
            drag = Drag::sketch;
            sketchPts.clear();
            sketchPts.push_back (p);
            return;
        }
        if (grabMode)
        {
            if (frozenHots.empty())
                frozenHots = hotSpots();
            for (const auto& h : frozenHots)
                if (std::fabs (freqToX (h.hz) - p.x) < 14.0f)
                {
                    grabHot = h;
                    drag = Drag::grab;
                    dragStartDesign = p;
                    return;
                }
        }
        const int hb = hitBand (p);
        if (hb >= 0)
        {
            if (midiLearn)
            {
                midiArm (fp::bandParam (hb, fp::bGain));
                armActive = juce::ModifierKeys::currentModifiers.isShiftDown();
                selectBand (hb);
                return;
            }
            selectBand (hb);
            drag = Drag::node;
            dragBand = hb;
            dragStartDesign = p;
            dragOffset = p - nodePosition (hb);
            dragStartFreq = bandValue (hb, fp::bFreq);
            dragStartGain = bandValue (hb, fp::bGain);
            return;
        }
        if (selBand >= 0)
        {
            selBand = -1;
            layoutPill();
            repaint();
        }
    }

    void MrFabPiView::mouseDrag (const juce::MouseEvent& e)
    {
        const auto p = toDesign (e.position);
        if (drag == Drag::sketch)
        {
            const auto grid = gridRect();
            const float x = juce::jlimit (grid.getX(), grid.getRight(), p.x);
            const float y = juce::jlimit (grid.getY(), grid.getBottom(), p.y);
            while (! sketchPts.empty() && sketchPts.back().x > x)   // backtracking erases
                sketchPts.pop_back();
            sketchPts.push_back ({ x, y });
            repaint (map.rect (24.0f, 91.0f, 870.0f, 344.0f));
            return;
        }
        if (drag == Drag::grab)
        {
            dragStartDesign = p;
            repaint (map.rect (24.0f, 91.0f, 870.0f, 344.0f));
            return;
        }
        if (drag != Drag::node || dragBand < 0 || ! bandExists (dragBand))
            return;

        const auto shape = static_cast<fp::Shape> (juce::jlimit (0, 9, juce::roundToInt (bandValue (dragBand, fp::bShape))));
        const bool gains = shape == fp::Shape::bell || shape == fp::Shape::lowShelf || shape == fp::Shape::highShelf
                           || shape == fp::Shape::tiltShelf || shape == fp::Shape::flatTilt;
        const bool fine = e.mods.isShiftDown();
        const bool freqOnly = e.mods.isAltDown() && param (fp::pianoVisibleIndex) < 0.5f;
        const bool gainOnly = e.mods.isCtrlDown() || e.mods.isCommandDown();
        double newF = dragStartFreq, newG = dragStartGain;
        if (! gainOnly)
        {
            const float x = fine ? nodePosition (dragBand).x + (p.x - dragOffset.x - nodePosition (dragBand).x) * 0.1f : p.x - dragOffset.x;
            newF = juce::jlimit (10.0, 30000.0, snapFreq (xToFreq (x)));
        }
        if (gains && ! freqOnly)
        {
            const double scale = std::max (0.05, static_cast<double> (param (fp::gainScaleIndex)));
            const double raw = yToDb (p.y - dragOffset.y) / scale;
            newG = fine ? dragStartGain + (raw - dragStartGain) * 0.1 : raw;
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
        repaint (map.rect (24.0f, 91.0f, 870.0f, 344.0f));
    }

    void MrFabPiView::mouseUp (const juce::MouseEvent& e)
    {
        const auto p = toDesign (e.position);
        if (drag == Drag::sketch)
            commitSketch();
        else if (drag == Drag::grab)
        {
            if (std::fabs (p.y - dragStartDesign.y) >= 0.0f)
                commitGrab (grabHot, yToDb (p.y));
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
            const auto n = nodePosition (hb);
            const auto r = map.rect (n.x - 36.0f, n.y - 30.0f, 72.0f, 22.0f);
            beginTextEntry (hb, static_cast<int> (PF::freq), r);
            return;
        }
        (void) addBandAt (xToFreq (p.x), yToDb (p.y), true);
    }

    void MrFabPiView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        if (w.deltaY == 0.0f)
            return;
        const auto p = toDesign (e.position);
        if (! gridRect().expanded (6.0f).contains (p))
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
            if (auto* top = getTopLevelComponent())
                if (auto* peer = top->getPeer())
                    if (peer->isFullScreen()) { peer->setFullScreen (false); return true; }
            if (sketchMode || grabMode || midiLearn)
            {
                sketchMode = grabMode = midiLearn = false;
                armedParam = -1;
                syncControls();
                return true;
            }
            return false;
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
            int n = selBand;
            for (int i = 0; i < fp::bandCount; ++i)
            {
                n = (n + (shift ? fp::bandCount - 1 : 1)) % fp::bandCount;
                if (bandExists (n)) { selectBand (n); break; }
            }
            return true;
        }
        if (code == juce::KeyPress::returnKey)
        {
            const auto n = nodePosition (selBand);
            beginTextEntry (selBand, static_cast<int> (PF::freq), map.rect (n.x - 36.0f, n.y - 30.0f, 72.0f, 22.0f));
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
