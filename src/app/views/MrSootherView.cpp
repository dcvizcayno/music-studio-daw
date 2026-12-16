#include "MrSootherView.h"

#include "EffectEditor.h"
#include "EffectPresetView.h"
#include "../EffectPresets.h"
#include "../GuideLibrary.h"
#include "../SetupSettings.h"

#include <ms/dsp/BuiltInPresets.h>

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
    namespace sd = dsp::mrSoother;

    namespace
    {
        constexpr float kPi = juce::MathConstants<float>::pi;
        constexpr int kPts = sd::spectrumPoints;

        // Non-ASCII glyphs are built at run time so every narrow literal in this file stays pure ASCII.
        [[nodiscard]] juce::String dotChar()   { return juce::String::charToString (static_cast<juce::juce_wchar> (0x00b7)); }
        [[nodiscard]] juce::String arrowChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2192)); }
        [[nodiscard]] juce::String minusChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x2212)); }
        [[nodiscard]] juce::String starChar (bool on) { return juce::String::charToString (static_cast<juce::juce_wchar> (on ? 0x2605 : 0x2606)); }
        [[nodiscard]] juce::String caretChar() { return juce::String::charToString (static_cast<juce::juce_wchar> (0x25be)); }

        constexpr std::array<const char*, 8> kShapeNames { "Bell", "Low Shelf", "High Shelf", "Low Cut", "High Cut", "Band Pass", "Band Reject", "Tilt" };
        constexpr std::array<int, 5> kRanges { 3, 6, 9, 12, 18 };
        constexpr const char* kFavouritesKey = "mrSootherFavourites";
        constexpr const char* kDefaultPresetKey = "mrSootherDefaultPreset";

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
        [[nodiscard]] juce::Colour contentOn (juce::Colour c, juce::Colour bg) noexcept
        {
            return contrastOf (c, bg) >= 3.0 ? c : colour::text;
        }
        [[nodiscard]] juce::Colour readableOn (juce::Colour bg) noexcept
        {
            return contrastOf (colour::textDim, bg) >= 4.5 ? colour::textDim : colour::text;
        }
        [[nodiscard]] juce::Colour bandColour (int band) noexcept
        {
            switch (band % 7)
            {
                case 0: return colour::band1;
                case 1: return colour::band2;
                case 2: return colour::band3;
                case 3: return colour::band4;
                case 4: return colour::band5;
                case 5: return colour::band6;
                default: return colour::band7;
            }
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
        [[nodiscard]] float sanitize (int i, float v)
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
            int i = 0;
            for (const auto& sp : sd::specs())
            {
                const auto it = e.params.find (sp.id);
                out[sp.id] = sanitize (i, it != e.params.end() ? it->second : sp.defaultValue);
                ++i;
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

        [[nodiscard]] juce::String formatHz (double hz)
        {
            if (hz >= 10000.0) return juce::String (hz / 1000.0, 1) + " kHz";
            if (hz >= 1000.0)  return juce::String (hz / 1000.0, 2) + " kHz";
            if (hz >= 100.0)   return juce::String (juce::roundToInt (hz)) + " Hz";
            return juce::String (hz, 1) + " Hz";
        }
        [[nodiscard]] juce::String formatShortHz (double hz)
        {
            if (hz >= 1000.0) return juce::String (hz / 1000.0, hz >= 10000.0 ? 0 : 1) + "k";
            return juce::String (juce::roundToInt (hz));
        }
        [[nodiscard]] juce::String signedDb (double db, int decimals = 1)
        {
            double r = std::round (db * std::pow (10.0, decimals)) / std::pow (10.0, decimals);
            if (r == 0.0) r = 0.0;
            return juce::String (r > 0.0 ? "+" : "") + juce::String (r, decimals).replace ("-", minusChar());
        }

        /** Draws text inside `r` (design units, under a scale transform of `ui`). The font starts at `px`, shrinks
            to fit the width down to `minDevicePx` device pixels, and only then falls back to an ellipsis. */
        void drawFit (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification just,
                      float px, Weight weight, float uiScale, float minDevicePx = 8.5f, bool mono = false)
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

        void roundedRect (juce::Graphics& g, juce::Rectangle<float> r, float rad, int seg, bool fillIt)
        {
            const bool left = seg == 0 || seg == 1, right = seg == 0 || seg == 3;
            juce::Path p;
            p.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), rad, rad, left, right, left, right);
            if (fillIt)
                g.fillPath (p);
            else
                g.strokePath (p, juce::PathStrokeType (1.0f));
        }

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

        /** "All controls": every one of the 80 parameters as plain stock controls. */
        struct Rack final : public juce::Component, private juce::Timer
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

            Rack (std::function<float (int)> getter, std::function<void (int, float, bool)> setter,
                  std::function<void (int, bool)> gesture)
                : get (std::move (getter)), set (std::move (setter)), gest (std::move (gesture))
            {
                for (int i = 0; i < sd::paramCount; ++i)
                {
                    auto row = std::make_unique<Row>();
                    row->index = i;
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
                const juce::String nm = juce::String::fromUTF8 (sp->name);
                r.label.setText (nm, juce::dontSendNotification);
                r.label.setFont (font (type::body, Weight::semibold));
                r.label.setColour (juce::Label::textColourId, colour::text);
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
                        gest (rp->index, true);
                        set (rp->index, static_cast<float> (rp->combo.getSelectedId() - 1), false);
                        gest (rp->index, false);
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
                        gest (rp->index, true);
                        set (rp->index, rp->toggle.getToggleState() ? 1.0f : 0.0f, false);
                        gest (rp->index, false);
                    };
                }
                else
                {
                    r.slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    r.slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 86, 22);
                    r.slider.setRange (static_cast<double> (sp->min), static_cast<double> (sp->max), 0.0);
                    if (sp->logarithmic && sp->min > 0.0f)
                        r.slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (sp->min) * sp->max));
                    r.slider.setTextValueSuffix (juce::String (" ") + sp->unit);
                    r.slider.setTitle (nm);
                    r.slider.setDoubleClickReturnValue (true, static_cast<double> (sp->defaultValue));
                    r.slider.onDragStart = [this, rp] { dragging = true; gest (rp->index, true); };
                    r.slider.onDragEnd = [this, rp] { gest (rp->index, false); dragging = false; };
                    r.slider.onValueChange = [this, rp]
                    {
                        if (syncing) return;
                        const float v = static_cast<float> (rp->slider.getValue());
                        if (dragging)
                            set (rp->index, v, false);
                        else
                        {
                            gest (rp->index, true);
                            set (rp->index, v, false);
                            gest (rp->index, false);
                        }
                    };
                }
            }

            void sync()
            {
                syncing = true;
                for (auto& r : rows)
                {
                    const float v = get (r->index);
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
                viewport.setBounds (r);
                const int rowH = 34, w = std::max (200, viewport.getMaximumVisibleWidth());
                int y = 0;
                for (auto& row : rows)
                {
                    if (row->index == sd::globalParamCount)
                        y += 10;
                    row->label.setBounds (0, y, 170, rowH - 4);
                    const juce::Rectangle<int> c (176, y, w - 180, rowH - 4);
                    row->combo.setBounds (c);
                    row->toggle.setBounds (c);
                    row->slider.setBounds (c);
                    y += rowH;
                }
                content.setSize (w, y + 8);
            }

            std::function<float (int)> get;
            std::function<void (int, float, bool)> set;
            std::function<void (int, bool)> gest;
            juce::Viewport viewport;
            juce::Component content;
            std::vector<std::unique_ptr<Row>> rows;
            bool syncing = false, dragging = false;
        };
    }

    // =========================================================================================
    struct MrSootherView::ResizeHandle final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeHandle (MrSootherView& o) : owner (o)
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

    // -----------------------------------------------------------------------------------------
    MrSootherView::MrSootherView (Studio& s, model::Id id) : studio (s), effectId (id)
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        model = sd::create();
        for (size_t i = 0; i < values.size(); ++i)
            values[i] = sanitize (static_cast<int> (i), specAt (static_cast<int> (i)) != nullptr ? specAt (static_cast<int> (i))->defaultValue : 0.0f);
        smoothIn0.fill (-120.0f); smoothIn1.fill (-120.0f); smoothCut0.fill (0.0f); smoothCut1.fill (0.0f);
        for (size_t i = 0; i < sensCurveFreq.size(); ++i)
            sensCurveFreq[i] = 20.0 * std::pow (1000.0, static_cast<double> (i) / static_cast<double> (sensCurveFreq.size() - 1));
        {
            const auto env = juce::SystemStats::getEnvironmentVariable ("MS_REDUCED_MOTION", "0").trim().toLowerCase();
            reducedMotion = env == "1" || env == "true" || env == "yes";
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
        search->setFont (font (13.0f));
        search->setColour (juce::TextEditor::backgroundColourId, colour::control);
        search->setColour (juce::TextEditor::textColourId, colour::text);
        search->setColour (juce::TextEditor::outlineColourId, colour::line);
        search->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
        search->onTextChange = [this] { searchText = search->getText().trim().toLowerCase(); presetScroll = 0; buildLayout(); repaint(); };
        search->onEscapeKey = [this] { search->clear(); searchText.clear(); grabKeyboardFocus(); };
        addChildComponent (*search);

        resizeHandle = std::make_unique<ResizeHandle> (*this);
        addAndMakeVisible (*resizeHandle);

        studio.addListener (this);
        refresh();
        startTimerHz (30);
    }

    MrSootherView::~MrSootherView()
    {
        stopTimer();
        studio.removeListener (this);
        if (auto* fx = liveEffect())
            sd::setAuditionMode (*fx, sd::AuditionMode::normal);
    }

    model::Effect* MrSootherView::effect() { return studio.project().findEffect (effectId); }

    int MrSootherView::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    dsp::Effect* MrSootherView::liveEffect() const
    {
        // The live instance is owned by the audio engine; audition, clip reset and bypass are lock-free atomics on it.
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

    void MrSootherView::setBandValue (int band, int offset, float value, bool checkpoint)
    {
        if (band < 0 || band >= sd::bandCount)
            return;
        setParam (sd::bandParam (band, offset), value, checkpoint);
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

    void MrSootherView::storeUiState()
    {
        const std::string blob = sd::encodeState (uiSt);
        lastBlob = blob;
        edit ([blob] (model::Effect& e) { e.pluginState = model::SharedBlob (blob); }, false);
    }

    void MrSootherView::setAudition (sd::AuditionMode m)
    {
        audition = m;
        if (auto* fx = liveEffect())
            sd::setAuditionMode (*fx, m);
        if (m == sd::AuditionMode::bandListen && selBand >= 0)
            if (auto* fx = liveEffect())
                sd::setListenBand (*fx, selBand);
        relayout();
    }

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
        repaint();
    }

    void MrSootherView::selectBand (int band)
    {
        selBand = (band >= 0 && band < sd::bandCount) ? band : -1;
        uiSt.selectedBand = selBand;
        relayout();
    }

    void MrSootherView::setPresetStudioOpen (bool open)
    {
        uiSt.presetDrawerOpen = open;
        if (search != nullptr)
            search->setVisible (open);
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
        relayout();
    }

    void MrSootherView::relayout()
    {
        buildLayout();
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
        int i = 0;
        for (const auto& sp : sd::specs())
        {
            values[static_cast<size_t> (i)] = live.at (sp.id);
            ++i;
        }
        bypassed = e->bypassed;
        const std::string blob = e->pluginState.str();
        if (blob != lastBlob)
        {
            lastBlob = blob;
            sd::UiState s;
            if (sd::decodeState (blob, s))
                uiSt = s;
            else
                uiSt = sd::UiState {};
            selBand = uiSt.selectedBand;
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
        repaint();
    }

    // -----------------------------------------------------------------------------------------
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
                pe.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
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
                pe.params[specs[i].id] = sanitize (static_cast<int> (i), vals[i]);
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
        const bool keepQuality = uiSt.qualityLock, keepLatency = uiSt.lowLatencyLock;
        // A preset replaces every sound parameter (a missing one means its default, so old bands are cleared). It never
        // touches routing, the global look, bypass or the window size, and it respects the two recall locks.
        edit ([params = chosen.params, keepQuality, keepLatency] (model::Effect& fx)
        {
            for (const auto& sp : sd::specs())
            {
                const std::string id (sp.id);
                if (keepQuality && (id == "quality" || id == "phase"))
                    continue;
                if (keepLatency && id == "lowLatency")
                    continue;
                const auto it = params.find (id);
                fx.params[id] = it != params.end() ? it->second : sp.defaultValue;
            }
        }, ! wasPreviewing);
        setAudition (sd::AuditionMode::normal);   // an audition never survives a preset change
        selBand = -1;
        uiSt.selectedBand = -1;
        studio.setMessage ("Mr. Soother preset: " + chosen.name);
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

    void MrSootherView::showPresetMenu()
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
        menu.addItem (2, "Open the Preset Studio drawer");
        menu.addItem (3, "Open the preset browser...");
        const auto where = juce::Rectangle<int> (map.rect (230.0f, 8.0f, 190.0f, 32.0f));
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (where)),
                            [safe = juce::Component::SafePointer<MrSootherView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1)
                                    safe->promptSavePreset (false);
                                else if (result == 2)
                                    safe->setPresetStudioOpen (true);
                                else if (result == 3)
                                    EffectPresetView::open (safe->studio, safe->effectId, *safe);
                                else if (result >= 1000)
                                    safe->applyPreset (result - 1000, false);
                            });
    }

    void MrSootherView::promptSavePreset (bool rename)
    {
        if (effect() == nullptr)
            return;
        if (rename && (selectedPresetRow < 0 || presetEntries[static_cast<size_t> (selectedPresetRow)].readOnly))
        {
            studio.setMessage ("Mr. Soother: factory presets are read-only. Choose one of your own presets to rename it.");
            return;
        }
        auto* w = new juce::AlertWindow (rename ? "Rename Mr. Soother Preset" : "Save Mr. Soother Preset",
                                         rename ? "Gives the preset a new name." : "Saves the current Mr. Soother sound settings to your preset library.",
                                         juce::MessageBoxIconType::NoIcon);
        const juce::String start = rename ? presetEntries[static_cast<size_t> (selectedPresetRow)].name
                                          : (lastLoadedPresetName.isNotEmpty() ? lastLoadedPresetName + " Custom" : juce::String ("My Soother Setting"));
        w->addTextEditor ("name", start);
        w->addButton (rename ? "Rename" : "Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        centreWindowOnActiveMonitor (*w, this);
        const int oldRow = selectedPresetRow;
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<MrSootherView> (this), w, rename, oldRow] (int result)
        {
            if (safe == nullptr || result != 1)
                return;
            if (rename && oldRow >= 0 && static_cast<size_t> (oldRow) < safe->presetEntries.size())
            {
                const auto oldName = safe->presetEntries[static_cast<size_t> (oldRow)].name;
                safe->saveUserPreset (w->getTextEditorContents ("name"));
                if (oldName != w->getTextEditorContents ("name").trim())
                {
                    const auto f = effectPresets::fileFor (effectPresets::folderFor (safe->studio.userLibraryFolder(), dsp::EffectType::mrSoother), oldName);
                    if (f.existsAsFile())
                        f.deleteFile();
                    safe->reloadPresets();
                    safe->relayout();
                }
            }
            else
                safe->saveUserPreset (w->getTextEditorContents ("name"));
        }), true);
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

    void MrSootherView::deleteUserPreset()
    {
        if (selectedPresetRow < 0 || static_cast<size_t> (selectedPresetRow) >= presetEntries.size())
            return;
        const auto& pe = presetEntries[static_cast<size_t> (selectedPresetRow)];
        if (pe.readOnly)
        {
            studio.setMessage ("Mr. Soother: factory presets are read-only and cannot be deleted.");
            return;
        }
        const auto f = effectPresets::fileFor (effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrSoother), pe.name);
        if (f.existsAsFile())
            f.deleteFile();
        studio.setMessage ("Mr. Soother: deleted user preset " + pe.name + ".");
        selectedPresetRow = -1;
        reloadPresets();
        studio.saveBrowserLibrary();
        refresh();
    }

    void MrSootherView::restorePreset()
    {
        const int idx = selectedPresetRow >= 0 ? selectedPresetRow : activePresetIndex;
        if (idx >= 0)
            applyPreset (idx, false);
        else
            studio.setMessage ("Mr. Soother: choose a preset in the list first.");
    }

    void MrSootherView::setDefaultPreset()
    {
        const int idx = selectedPresetRow >= 0 ? selectedPresetRow : activePresetIndex;
        if (idx < 0 || static_cast<size_t> (idx) >= presetEntries.size())
        {
            studio.setMessage ("Mr. Soother: choose a preset in the list first.");
            return;
        }
        defaultPresetId = presetEntries[static_cast<size_t> (idx)].id;
        juce::PropertiesFile props (setup::appSettingsOptions());
        props.setValue (kDefaultPresetKey, defaultPresetId);
        props.saveIfNeeded();
        studio.setMessage ("Mr. Soother: " + presetEntries[static_cast<size_t> (idx)].name + " is now your default preset.");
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

    void MrSootherView::updatePresetLabel (const std::map<std::string, float>& live)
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
    }

    // -----------------------------------------------------------------------------------------
    // A / B compare, bypass
    void MrSootherView::captureActiveSlot()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const auto live = captureParams (*e);
        auto& dst = abSlots[static_cast<size_t> (activeAbSlot)];
        dst = live;
        if (! abInitialized)
        {
            abSlots[1 - static_cast<size_t> (activeAbSlot)] = dst;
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

    // -----------------------------------------------------------------------------------------
    // Menus and windows
    void MrSootherView::showScaleMenu()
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
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (map.rect (826.0f, 8.0f, 62.0f, 32.0f))),
                            [safe = juce::Component::SafePointer<MrSootherView> (this)] (int result)
                            {
                                if (safe == nullptr || result == 0)
                                    return;
                                if (result == 1000)
                                    safe->toggleFullScreen();
                                else if (result == 1001)
                                {
                                    MrSootherView::saveDefaultScale (safe->currentScale());
                                    safe->studio.setMessage ("Mr. Soother: saved " + juce::String (juce::roundToInt (safe->currentScale() * 100.0f)) + "% as the default size for new windows.");
                                }
                                else if (result == 1002)
                                {
                                    MrSootherView::resetDefaultScale();
                                    safe->studio.setMessage ("Mr. Soother: default size for new windows reset to 100%. This window is unchanged.");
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

    void MrSootherView::showHelp()
    {
        if (helpWindow() != nullptr)
        {
            helpWindow()->toFront (true);
            return;
        }
        const auto* guide = guides::find ("mr-soother");
        if (guide == nullptr)
        {
            studio.setMessage ("Mr. Soother: the help guide is not available in this build.");
            return;
        }
        auto content = std::make_unique<HelpContent> (*guide);
        const auto area = activeMonitorArea (this);
        content->setSize (std::max (320, std::min (720, area.getWidth() - 80)), std::max (240, std::min (640, area.getHeight() - 120)));
        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr. Soother - walkthroughs and tips";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = launchDialogOnActiveMonitor (o, this);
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

    void MrSootherView::showAllControls()
    {
        if (rackWindow() != nullptr)
        {
            rackWindow()->toFront (true);
            return;
        }
        auto content = std::make_unique<Rack> (
            [safe = juce::Component::SafePointer<MrSootherView> (this)] (int i) { return safe != nullptr ? safe->param (i) : 0.0f; },
            [safe = juce::Component::SafePointer<MrSootherView> (this)] (int i, float v, bool cp) { if (safe != nullptr) safe->setParam (i, v, cp); },
            [safe = juce::Component::SafePointer<MrSootherView> (this)] (int i, bool b) { if (safe != nullptr) safe->beginGesture (i, b); });
        content->setSize (540, 580);
        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = "Mr. Soother " + dotChar() + " All controls (" + juce::String (sd::paramCount) + ")";
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        rackWindow() = launchDialogOnActiveMonitor (o, this);
    }

    void MrSootherView::showShapeMenu()
    {
        if (selBand < 0)
            return;
        juce::PopupMenu m;
        const int cur = juce::roundToInt (bandValue (selBand, sd::bShape));
        for (int i = 0; i < sd::shapeCount; ++i)
            m.addItem (i + 1, kShapeNames[static_cast<size_t> (i)], true, i == cur);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe = juce::Component::SafePointer<MrSootherView> (this), band = selBand] (int r)
        {
            if (safe != nullptr && r > 0)
                safe->setChoice (sd::bandParam (band, sd::bShape), static_cast<float> (r - 1));
        });
    }

    void MrSootherView::showRangeMenu()
    {
        juce::PopupMenu m;
        for (const int r : kRanges)
            m.addItem (r, juce::String ("+/- ") + juce::String (r) + " dB", true, r == uiSt.plotRangeDb);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe = juce::Component::SafePointer<MrSootherView> (this)] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            safe->uiSt.plotRangeDb = r;
            safe->storeUiState();
            safe->relayout();
        });
    }

    void MrSootherView::showKeyMenu()
    {
        juce::PopupMenu m;
        m.addItem (1, "Internal: detect on this track", true, param (sd::keyModeIndex) < 0.5f);
        m.addItem (2, "External: duck from the track chosen as this effect's key", true, param (sd::keyModeIndex) >= 0.5f);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe = juce::Component::SafePointer<MrSootherView> (this)] (int r)
        {
            if (safe != nullptr && r > 0)
                safe->setChoice (sd::keyModeIndex, r == 2 ? 1.0f : 0.0f);
        });
    }

    // -----------------------------------------------------------------------------------------
    // Bands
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
            studio.setMessage ("Mr. Soother: 8 of 8 bands are in use. Delete one to add another.");
            return -1;
        }
        studio.checkpoint();
        std::vector<std::pair<int, float>> ch {
            { sd::bandParam (b, sd::bEnabled), 1.0f }, { sd::bandParam (b, sd::bShape), 0.0f },
            { sd::bandParam (b, sd::bFreq), static_cast<float> (juce::jlimit (20.0, 20000.0, freqHz)) },
            { sd::bandParam (b, sd::bSens), static_cast<float> (juce::jlimit (-12.0, 12.0, sensDb)) },
            { sd::bandParam (b, sd::bQ), b < 2 ? (b == 0 ? 1.35f : 1.7f) : 1.0f },
            { sd::bandParam (b, sd::bSlope), 12.0f }, { sd::bandParam (b, sd::bFocus), 0.0f } };
        setParams (ch, false);
        selectBand (b);
        studio.setMessage ("Mr. Soother: band " + juce::String (b + 1) + " added (" + juce::String (bandsInUse()) + " of 8).");
        return b;
    }

    void MrSootherView::removeBand (int band)
    {
        if (band < 0 || band >= sd::bandCount)
            return;
        studio.checkpoint();
        setParam (sd::bandParam (band, sd::bEnabled), 0.0f, false);
        if (selBand == band)
            selectBand (-1);
        if (audition == sd::AuditionMode::bandListen)
            setAudition (sd::AuditionMode::normal);
    }

    void MrSootherView::resetBand (int band)
    {
        if (band < 0 || band >= sd::bandCount)
            return;
        studio.checkpoint();
        const float q = band == 0 ? 1.35f : (band == 1 ? 1.7f : 1.0f);
        const float sens = band == 0 ? 5.0f : (band == 1 ? 3.0f : 0.0f);
        setParams ({ { sd::bandParam (band, sd::bShape), 0.0f }, { sd::bandParam (band, sd::bSens), sens }, { sd::bandParam (band, sd::bQ), q },
                     { sd::bandParam (band, sd::bSlope), 12.0f }, { sd::bandParam (band, sd::bFocus), 0.0f } }, false);
    }

    void MrSootherView::nudgeBand (int band, double octaves, double sensDelta)
    {
        if (band < 0 || band >= sd::bandCount)
            return;
        beginGesture (sd::bandParam (band, sd::bFreq), true);
        const double f = juce::jlimit (20.0, 20000.0, static_cast<double> (bandValue (band, sd::bFreq)) * std::exp2 (octaves));
        const double s = juce::jlimit (-12.0, 12.0, static_cast<double> (bandValue (band, sd::bSens)) + sensDelta);
        setParams ({ { sd::bandParam (band, sd::bFreq), static_cast<float> (f) }, { sd::bandParam (band, sd::bSens), static_cast<float> (s) } }, false);
        beginGesture (sd::bandParam (band, sd::bFreq), false);
    }

    void MrSootherView::beginTextEntry (const Hit& h)
    {
        if (h.param < 0 || (h.kind != Kind::dial && h.kind != Kind::slider))
            return;
        entry = std::make_unique<juce::TextEditor>();
        entry->setFont (font (13.0f));
        entry->setColour (juce::TextEditor::backgroundColourId, colour::raised);
        entry->setColour (juce::TextEditor::textColourId, colour::text);
        entry->setColour (juce::TextEditor::outlineColourId, colour::accent);
        entry->setTitle ("Value");
        const auto* sp = specAt (h.param);
        if (sp == nullptr)
            return;
        entry->setText (juce::String (param (h.param), sp->max > 100.0f ? 1 : 2), false);
        entryHit = h;
        const auto area = map.rect (h.r.getX(), h.r.getY(), std::max (70.0f, h.r.getWidth()), std::max (22.0f, std::min (28.0f, h.r.getHeight())));
        entry->setBounds (area);
        auto finish = [this] (bool commit)
        {
            if (entry == nullptr)
                return;
            const auto text = entry->getText().trim().toLowerCase();
            const auto hit = entryHit;
            if (commit && text.isNotEmpty())
            {
                double v = text.getDoubleValue();
                if (text.endsWithChar ('k'))
                    v = text.dropLastCharacters (1).getDoubleValue() * 1000.0;
                beginGesture (hit.param, true);
                setParam (hit.param, static_cast<float> (v), false);
                beginGesture (hit.param, false);
            }
            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MrSootherView> (this)]
            {
                if (safe != nullptr)
                {
                    safe->entry.reset();
                    safe->grabKeyboardFocus();
                }
            });
        };
        entry->onReturnKey = [finish] { finish (true); };
        entry->onEscapeKey = [finish] { finish (false); };
        entry->onFocusLost = [finish] { finish (true); };
        addAndMakeVisible (*entry);
        entry->grabKeyboardFocus();
        entry->selectAll();
    }

    // =========================================================================================
    // Geometry
    void MrSootherView::updateMap()
    {
        const float w = static_cast<float> (std::max (1, getWidth())), h = static_cast<float> (std::max (1, getHeight()));
        map.s = std::min (w / static_cast<float> (baseWidth), h / static_cast<float> (baseHeight));
        map.ox = (w - static_cast<float> (baseWidth) * map.s) * 0.5f;
        map.oy = (h - static_cast<float> (baseHeight) * map.s) * 0.5f;
    }

    void MrSootherView::resized()
    {
        updateMap();
        if (resizeHandle != nullptr)
        {
            const int sz = std::max (14, juce::roundToInt (22.0f * map.s));
            resizeHandle->setBounds (getWidth() - sz, getHeight() - sz, sz, sz);
            resizeHandle->toFront (false);
        }
        buildLayout();
    }

    juce::Point<float> MrSootherView::toDesign (juce::Point<float> d) const noexcept
    {
        return { (d.x - map.ox) / std::max (0.01f, map.s), (d.y - map.oy) / std::max (0.01f, map.s) };
    }

    juce::Rectangle<float> MrSootherView::gridRect() const noexcept
    {
        return { canvasRect.getX() + 36.0f, canvasRect.getY() + 24.0f, canvasRect.getWidth() - 46.0f, canvasRect.getHeight() - 24.0f - 22.0f };
    }
    float MrSootherView::freqToX (double hz) const noexcept
    {
        const auto g = gridRect();
        return g.getX() + static_cast<float> (std::log (juce::jlimit (20.0, 20000.0, hz) / 20.0) / std::log (1000.0)) * g.getWidth();
    }
    double MrSootherView::xToFreq (float x) const noexcept
    {
        const auto g = gridRect();
        const double n = juce::jlimit (0.0, 1.0, static_cast<double> ((x - g.getX()) / std::max (1.0f, g.getWidth())));
        return 20.0 * std::pow (1000.0, n);
    }
    float MrSootherView::dbToY (double db) const noexcept
    {
        const auto g = gridRect();
        return g.getCentreY() - static_cast<float> (db / rangeDb()) * (g.getHeight() * 0.5f);
    }
    double MrSootherView::yToDb (float y) const noexcept
    {
        const auto g = gridRect();
        return static_cast<double> ((g.getCentreY() - y) / std::max (1.0f, g.getHeight() * 0.5f)) * rangeDb();
    }

    juce::Point<float> MrSootherView::nodePosition (int band) const noexcept
    {
        const auto shape = juce::roundToInt (bandValue (band, sd::bShape));
        const bool usesSens = shape <= static_cast<int> (sd::Shape::highShelf) || shape == static_cast<int> (sd::Shape::tilt);
        return { freqToX (bandValue (band, sd::bFreq)), dbToY (usesSens ? static_cast<double> (bandValue (band, sd::bSens)) : 0.0) };
    }

    int MrSootherView::hitNode (juce::Point<float> p) const noexcept
    {
        int best = -1;
        float bestD = 11.0f * 11.0f;
        for (int b = 0; b < sd::bandCount; ++b)
        {
            if (! bandOnNow (b))
                continue;
            const auto n = nodePosition (b);
            const float d = (n.x - p.x) * (n.x - p.x) + (n.y - p.y) * (n.y - p.y);
            if (d <= bestD)
            {
                bestD = d;
                best = b;
            }
        }
        return best;
    }

    int MrSootherView::hitIndexAt (juce::Point<float> p) const noexcept
    {
        const bool blockedByTilt = tiltOpen && tiltRect.contains (p);
        for (int i = static_cast<int> (hits.size()) - 1; i >= 0; --i)
        {
            const auto& h = hits[static_cast<size_t> (i)];
            if (h.kind == Kind::label || ! h.r.contains (p))
                continue;
            if (blockedByTilt && ! h.overlay)
                continue;
            return i;
        }
        return -1;
    }

    // =========================================================================================
    // Layout: every control is a Hit; painting and mouse handling both read this list.
    void MrSootherView::addChip (juce::Rectangle<float> r, Act a, const juce::String& text, const juce::String& tip, bool on, int arg, bool enabled, int seg)
    {
        Hit h;
        h.r = r; h.kind = Kind::chip; h.act = a; h.arg = arg; h.text = text; h.tip = tip; h.on = on; h.enabled = enabled; h.seg = seg;
        hits.push_back (std::move (h));
    }

    void MrSootherView::addParamSeg (juce::Rectangle<float> r, int param, int value, const juce::String& text, const juce::String& tip, int seg, bool enabled, bool forceOn)
    {
        Hit h;
        h.r = r; h.kind = Kind::seg; h.param = param; h.arg = value; h.text = text; h.tip = tip; h.seg = seg; h.enabled = enabled;
        h.on = forceOn || juce::roundToInt (this->param (param)) == value;
        hits.push_back (std::move (h));
    }

    void MrSootherView::addDial (juce::Rectangle<float> r, int param, const juce::String& label, const juce::String& tip)
    {
        Hit h;
        h.r = r; h.kind = Kind::dial; h.param = param; h.text = label; h.tip = tip;
        hits.push_back (std::move (h));
    }

    void MrSootherView::addSlider (juce::Rectangle<float> r, int param, const juce::String& label, const juce::String& tip, bool dim)
    {
        Hit h;
        h.r = r; h.kind = Kind::slider; h.param = param; h.text = label; h.tip = tip; h.dim = dim;
        hits.push_back (std::move (h));
    }

    void MrSootherView::buildLayout()
    {
        updateMap();
        hits.clear();
        const bool drawer = uiSt.presetDrawerOpen;
        const bool monitorOn = uiSt.viewMode == 1;
        const bool ll = param (sd::lowLatencyIndex) >= 0.5f;
        const float x0 = drawer ? 262.0f : 12.0f;
        const float right = 948.0f;
        const float canvasRight = monitorOn ? 480.0f : 712.0f;
        canvasRect = { x0, 82.0f, canvasRight - x0, 252.0f };
        rightPanel = { 720.0f, 82.0f, 228.0f, 252.0f };
        monitorRect = monitorOn ? juce::Rectangle<float> (488.0f, 82.0f, 224.0f, 252.0f) : juce::Rectangle<float>();
        drawerRect = drawer ? juce::Rectangle<float> (8.0f, 50.0f, 244.0f, 458.0f) : juce::Rectangle<float>();
        tiltRect = tiltOpen ? juce::Rectangle<float> (x0, 168.0f, right - x0, 230.0f) : juce::Rectangle<float>();

        // ---- header
        const float hy = 8.0f, hh = 32.0f;
        addChip ({ 124.0f, hy, 72.0f, hh }, Act::drawer, "Presets", "Preset Studio: a searchable drawer of the factory bank and your presets", drawer);
        addChip ({ 204.0f, hy, 24.0f, hh }, Act::prev, {}, "Previous preset (sound settings only)");
        addChip ({ 230.0f, hy, 190.0f, hh }, Act::presetMenu, presetLabel, "Choose a preset: factory and your own. A * marks changed settings");
        addChip ({ 422.0f, hy, 24.0f, hh }, Act::next, {}, "Next preset (sound settings only)");
        addChip ({ 456.0f, hy, 26.0f, hh }, Act::slotA, "A", "A / B compare: bank A", activeAbSlot == 0, 0, true, 1);
        addChip ({ 484.0f, hy, 26.0f, hh }, Act::slotB, "B", "A / B compare: bank B", activeAbSlot == 1, 0, true, 2);
        addChip ({ 512.0f, hy, 44.0f, hh }, Act::copyAb, activeAbSlot == 0 ? "A" + arrowChar() + "B" : "B" + arrowChar() + "A", "Copy the active bank to the other bank", false, 0, true, 3);
        addChip ({ 562.0f, hy, 46.0f, hh }, Act::undo, "Undo", "Undo the last edit", false, 0, studio.canUndo(), 1);
        addChip ({ 610.0f, hy, 46.0f, hh }, Act::redo, "Redo", "Redo the edit you undid", false, 0, studio.canRedo(), 3);
        addChip ({ 730.0f, hy, 92.0f, hh }, Act::power, bypassed ? "Bypass" : "Active", "Active / Bypass: the insert is skipped without changing settings; the unprocessed signal stays delay-aligned", ! bypassed);
        addChip ({ 826.0f, hy, 62.0f, hh }, Act::sizeMenu, (isCompact() ? juce::String() : juce::String ("Size ")) + juce::String (juce::roundToInt (currentScale() * 100.0f)) + "%", "Window size 50% - 200%. Set Current Size as Default applies to new Mr. Soother windows");
        addChip ({ 892.0f, hy, 56.0f, hh }, Act::help, "Help", "Open the Mr. Soother walkthroughs");

        // ---- row 2: mode, listen group, view
        const float ry = 46.0f, rh = 28.0f;
        addParamSeg ({ x0, ry, 52.0f, rh }, sd::modeIndex, 0, "Soft", "Soft: relative prominence with adaptive thresholds", 1);
        addParamSeg ({ x0 + 52.0f, ry, 52.0f, rh }, sd::modeIndex, 1, "Hard", "Hard: level-dependent thresholds and a firmer onset", 3);
        const bool keyUsable = param (sd::keyModeIndex) >= 0.5f && keyStatusNow() != sd::KeyStatus::missing;
        const float mx = x0 + 118.0f;
        {
            Hit h;
            h.r = { mx, ry, 54.0f, rh }; h.kind = Kind::seg; h.act = Act::auditNormal; h.text = "Mix"; h.seg = 1;
            h.on = audition == sd::AuditionMode::normal; h.tip = "Normal output: the Mix blend of dry and processed signal";
            hits.push_back (h);
            h.r = { mx + 54.0f, ry, 54.0f, rh }; h.act = Act::auditDelta; h.text = "Delta"; h.seg = 2;
            h.on = audition == sd::AuditionMode::delta; h.tip = "Delta: listen to exactly what is being removed (dry minus processed, before Mix and the trims)";
            hits.push_back (h);
            h.r = { mx + 108.0f, ry, 54.0f, rh }; h.act = Act::auditKey; h.text = "Key"; h.seg = 2;
            h.on = audition == sd::AuditionMode::keyListen; h.enabled = keyUsable;
            h.tip = keyUsable ? "Key Listen: hear the external key signal, then switch it off" : "Key Listen needs an external key. Choose a key track first";
            hits.push_back (h);
            h.r = { mx + 162.0f, ry, 54.0f, rh }; h.act = Act::auditBand; h.text = "Band"; h.seg = 3;
            h.on = audition == sd::AuditionMode::bandListen; h.enabled = selBand >= 0 && bandOnNow (selBand);
            h.tip = "Band Listen: hear what the selected band is listening to";
            hits.push_back (h);
        }
        addChip ({ mx + 232.0f, ry, 64.0f, rh }, Act::viewDesk, "Desk", "Spectrum Desk: the plot, bands and controls", uiSt.viewMode == 0, 0, true, 1);
        addChip ({ mx + 296.0f, ry, 76.0f, rh }, Act::viewMonitor, "Monitor", "Mastering Monitor: output meters, deepest cut and a 6 second reduction history", uiSt.viewMode == 1, 0, true, 3);
        addChip ({ mx + 386.0f, ry, 104.0f, rh }, Act::rangeMenu, "Range " + juce::String (uiSt.plotRangeDb) + " dB", "Plot range: 3, 6, 9, 12 or 18 dB");

        // ---- right panel
        {
            float y = rightPanel.getY();
            const float rx = rightPanel.getX(), rw = rightPanel.getWidth();
            addParamSeg ({ rx, y, rw * 0.5f, 24.0f }, sd::stereoModeIndex, 0, "L/R", "Left / Right: each channel is detected and treated on its own", 1);
            addParamSeg ({ rx + rw * 0.5f, y, rw * 0.5f, 24.0f }, sd::stereoModeIndex, 1, "M/S", "Mid / Side: energy-normalized, reversible encode", 3);
            y += 28.0f;
            addSlider ({ rx, y, rw, 32.0f }, sd::linkIndex, "Link", "Link: 0% processes each channel alone, 100% shares one detector");
            y += 36.0f;
            addSlider ({ rx, y, rw, 32.0f }, sd::focusIndex, "Focus", "Focus: negative favours left or mid, positive right or side. It only relaxes the other path");
            y += 36.0f;
            addParamSeg ({ rx, y, rw * 0.5f, 24.0f }, sd::keyModeIndex, 0, "Internal", "Internal: the program is its own detector", 1);
            addParamSeg ({ rx + rw * 0.5f, y, rw * 0.5f, 24.0f }, sd::keyModeIndex, 1, "External", "External: another track keys the cuts. Pick the key track in the mixer", 3);
            y += 28.0f;
            { Hit h; h.r = { rx, y, rw, 16.0f }; h.kind = Kind::label; h.text = keyStatusText(); h.tip = "Key status"; h.act = Act::keyChoice; hits.push_back (h); }
            y += 20.0f;
            for (int q = 0; q < 3; ++q)
            {
                const char* names[] { "Normal", "High", "Ultra" };
                addParamSeg ({ rx + 58.0f * static_cast<float> (q), y, 58.0f, 24.0f }, sd::qualityIndex, q, names[q],
                            ll ? "Quality is held at Normal while Low Latency is on; your choice is kept for later" : "Quality: Normal, High or Ultra detector update density",
                            q == 0 ? 1 : (q == 2 ? 3 : 2), ! ll, ll && q == 0);
            }
            addChip ({ rx + 180.0f, y, 48.0f, 24.0f }, Act::qualityLock, "Lock", "Lock: preset recall keeps the current Quality and Phase", uiSt.qualityLock);
            y += 28.0f;
            addParamSeg ({ rx, y, 87.0f, 24.0f }, sd::phaseIndex, 0, "Minimum", "Minimum phase: causal, almost no pre-ringing", 1, true, ll);
            addParamSeg ({ rx + 87.0f, y, 87.0f, 24.0f }, sd::phaseIndex, 1, "Linear", ll ? "Phase is held at Minimum while Low Latency is on" : "Linear phase: symmetric, reported delay", 3, ! ll, false);
            if (ll)
                hits.back().on = false;
            y += 28.0f;
            { Hit h; h.r = { rx, y, 174.0f, 24.0f }; h.kind = Kind::chip; h.param = sd::lowLatencyIndex; h.arg = -1; h.on = ll;
              h.text = ll ? "Low latency: On" : "Low latency: Off";
              h.tip = "Low Latency: a causal zero-sample tracking path (coarser 0.4 octave cuts). It enforces Normal and Minimum while on";
              hits.push_back (h); }
            addChip ({ rx + 180.0f, y, 48.0f, 24.0f }, Act::latencyLock, "Lock", "Lock: preset recall keeps the current Low Latency choice", uiSt.lowLatencyLock);
            y += 28.0f;
            { Hit h; h.r = { rx, y, rw, 16.0f }; h.kind = Kind::label; h.text = "latency"; h.tip = "Reported latency of the active path"; hits.push_back (h); }
        }

        // ---- inspector strip
        {
            const float iy = 340.0f;
            for (int b = 0; b < sd::bandCount; ++b)
            {
                Hit h;
                h.r = { x0 + 28.0f * static_cast<float> (b), iy, 26.0f, 24.0f }; h.kind = Kind::chip; h.act = Act::bandSelect; h.arg = b;
                h.text = juce::String (b + 1); h.on = selBand == b; h.dim = ! bandOnNow (b);
                h.tip = bandOnNow (b) ? "Select band " + juce::String (b + 1) : "Band " + juce::String (b + 1) + " is off. Click to select, then Enable";
                hits.push_back (h);
            }
            const bool full = bandsInUse() >= sd::bandCount;
            addChip ({ x0 + 228.0f, iy, 84.0f, 24.0f }, Act::addBand, full ? "8 of 8" : "Add band", full ? "All 8 bands are in use. Delete one to add another" : "Add a band (or double-click the plot)", false, 0, ! full);
            if (selBand >= 0)
            {
                const bool on = bandOnNow (selBand);
                addChip ({ right - 64.0f, iy, 64.0f, 24.0f }, Act::removeBand, "Delete", "Delete the selected band and restore its slot defaults", false, 0, on);
                addChip ({ right - 142.0f, iy, 74.0f, 24.0f }, Act::auditBand, "Listen", "Band Listen: hear what this band listens to", audition == sd::AuditionMode::bandListen, 0, on);
                addChip ({ right - 214.0f, iy, 68.0f, 24.0f }, Act::bandOn, on ? "Disable" : "Enable", "Switch the selected band off or on without losing its settings");
            }
            const float by = 370.0f;
            if (selBand >= 0)
            {
                const int shape = juce::roundToInt (bandValue (selBand, sd::bShape));
                const bool usesSens = shape <= static_cast<int> (sd::Shape::highShelf) || shape == static_cast<int> (sd::Shape::tilt);
                const bool usesQ = shape == static_cast<int> (sd::Shape::bell) || shape == static_cast<int> (sd::Shape::bandPass) || shape == static_cast<int> (sd::Shape::bandReject);
                const bool usesSlope = shape != static_cast<int> (sd::Shape::bell) && ! usesQ;
                const bool on = bandOnNow (selBand);
                addChip ({ x0, by, 92.0f, 28.0f }, Act::shapeMenu, juce::String (kShapeNames[static_cast<size_t> (juce::jlimit (0, 7, shape))]) + " " + caretChar(), "Band shape", false, 0, true);
                const float avail = right - (x0 + 100.0f);
                const float cw = avail / 5.0f;
                float cx = x0 + 100.0f;
                const juce::String sb = "b" + juce::String (selBand + 1).paddedLeft ('0', 2);
                (void) sb;
                addSlider ({ cx, by - 2.0f, cw - 6.0f, 32.0f }, sd::bandParam (selBand, sd::bFreq), "Frequency", "Band frequency (right-click to type a value)", ! on); cx += cw;
                addSlider ({ cx, by - 2.0f, cw - 6.0f, 32.0f }, sd::bandParam (selBand, sd::bSens), "Sensitivity", usesSens ? "Detector sensitivity at this band. Positive listens harder; it never boosts the program" : "Not used by this shape", ! on || ! usesSens); cx += cw;
                addSlider ({ cx, by - 2.0f, cw - 6.0f, 32.0f }, sd::bandParam (selBand, sd::bQ), "Q", usesQ ? "Band width (Q)" : "Not used by this shape", ! on || ! usesQ); cx += cw;
                addSlider ({ cx, by - 2.0f, cw - 6.0f, 32.0f }, sd::bandParam (selBand, sd::bSlope), "Slope", usesSlope ? "Edge steepness in dB per octave" : "Not used by this shape", ! on || ! usesSlope); cx += cw;
                addSlider ({ cx, by - 2.0f, cw - 6.0f, 32.0f }, sd::bandParam (selBand, sd::bFocus), "Band focus", "Band focus: -100 targets left or mid only, +100 right or side only", ! on);
            }
            else
            {
                Hit h; h.r = { x0, by, right - x0, 28.0f }; h.kind = Kind::label; h.text = "hint"; h.tip = "Band inspector"; hits.push_back (h);
            }
        }

        // ---- dial row
        {
            const float dy = 404.0f, dw = (right - x0 - 222.0f) / 6.0f;
            struct D { int p; const char* label; const char* tip; };
            const D dials[] {
                { sd::depthIndex, "Depth", "Depth: how strongly the detector acts. 0% applies exactly no reduction" },
                { sd::detailIndex, "Detail", "Detail: from broad balancing to narrow, selective cuts" },
                { sd::attackMsIndex, "Attack", "Attack: how fast a cut grows (before the frequency tilt)" },
                { sd::releaseMsIndex, "Release", "Release: how fast a cut relaxes (before the frequency tilt)" },
                { sd::maxCutDbIndex, "Max Cut", "Max Cut: the most attenuation, enforced after smoothing. Off at 0" },
                { sd::mixIndex, "Mix", "Mix: blend of dry and processed signal" } };
            for (int i = 0; i < 6; ++i)
                addDial ({ x0 + dw * static_cast<float> (i), dy, dw, 104.0f }, dials[i].p, dials[i].label, dials[i].tip);
            addChip ({ 734.0f, 428.0f, 214.0f, 28.0f }, Act::tilt, "Frequency tilt, range and gain " + caretChar(), "Tilt Detail, Attack and Release across frequency, set the detector window and the trims", tiltOpen);
            addChip ({ 734.0f, 464.0f, 214.0f, 28.0f }, Act::allControls, "All controls", "Open every one of the 80 parameters in a plain list");
        }

        // ---- monitor panel
        if (monitorOn)
        {
            const auto r = monitorRect;
            addChip ({ r.getX() + 120.0f, r.getY() + 102.0f, 96.0f, 24.0f }, Act::clipReset, "Reset clip", "Clear the clip lamps and the held peaks");
        }

        // ---- Preset Studio drawer
        if (drawer)
        {
            const auto cats = categories();
            const float cx = 16.0f, cy = 110.0f;
            for (int i = 0; i < cats.size(); ++i)
            {
                const int col = i % 3, row = i / 3;
                Hit h;
                h.r = { cx + 76.0f * static_cast<float> (col), cy + 22.0f * static_cast<float> (row), 74.0f, 20.0f };
                h.kind = Kind::chip; h.act = Act::category; h.arg = i; h.text = cats[i]; h.on = categoryIndex == i; h.tip = "Show " + cats[i];
                hits.push_back (h);
            }
            const auto vis = visiblePresets();
            const int rows = 9;
            presetScroll = juce::jlimit (0, std::max (0, static_cast<int> (vis.size()) - rows), presetScroll);
            for (int i = 0; i < rows; ++i)
            {
                const int k = presetScroll + i;
                if (k >= static_cast<int> (vis.size()))
                    break;
                const int idx = vis[static_cast<size_t> (k)];
                const auto& pe = presetEntries[static_cast<size_t> (idx)];
                Hit row;
                row.r = { 16.0f, 206.0f + 24.0f * static_cast<float> (i), 228.0f, 22.0f }; row.kind = Kind::chip; row.act = Act::presetRow; row.arg = idx;
                row.text = pe.name; row.on = idx == selectedPresetRow || idx == activePresetIndex; row.tip = pe.description.isNotEmpty() ? pe.description : pe.name;
                hits.push_back (row);
                Hit star;
                star.r = { 218.0f, 207.0f + 24.0f * static_cast<float> (i), 24.0f, 20.0f }; star.kind = Kind::chip; star.act = Act::presetStar; star.arg = idx;
                star.text = starChar (isFavourite (pe.id)); star.tip = "Favourite"; star.on = isFavourite (pe.id); star.seg = 0;
                hits.push_back (star);
            }
            const bool userRow = selectedPresetRow >= 0 && static_cast<size_t> (selectedPresetRow) < presetEntries.size() && ! presetEntries[static_cast<size_t> (selectedPresetRow)].readOnly;
            addChip ({ 16.0f, 432.0f, 72.0f, 22.0f }, Act::presetSave, "Save As", "Save the current settings as your own preset");
            addChip ({ 92.0f, 432.0f, 72.0f, 22.0f }, Act::presetRename, "Rename", "Rename the selected user preset (factory presets are read-only)", false, 0, userRow);
            addChip ({ 168.0f, 432.0f, 76.0f, 22.0f }, Act::presetDelete, "Delete", "Delete the selected user preset", false, 0, userRow);
            addChip ({ 16.0f, 458.0f, 110.0f, 22.0f }, Act::presetDefault, "Set default", "Make the selected preset your default");
            addChip ({ 132.0f, 458.0f, 112.0f, 22.0f }, Act::presetRestore, "Restore", "Reload the selected preset and discard edits");
            if (previewing)
            {
                addChip ({ 16.0f, 484.0f, 110.0f, 20.0f }, Act::presetCommit, "Commit", "Keep the previewed preset");
                addChip ({ 132.0f, 484.0f, 112.0f, 20.0f }, Act::presetCancel, "Cancel preview", "Restore the settings from before the preview");
            }
            if (search != nullptr)
            {
                search->setBounds (map.rect (16.0f, 78.0f, 228.0f, 26.0f));
                search->setVisible (true);
            }
        }
        else if (search != nullptr)
            search->setVisible (false);

        // ---- tilt drawer overlay (last, so it wins hit-testing)
        if (tiltOpen)
        {
            const float colW = (tiltRect.getWidth() - 48.0f) * 0.5f;
            const float lx = tiltRect.getX() + 16.0f, rx = lx + colW + 16.0f;
            float y = tiltRect.getY() + 34.0f;
            struct S { int p; const char* label; const char* tip; };
            const S left[] {
                { sd::tiltDetailLoIndex, "Detail tilt low", "Percentage points added to Detail below 500 Hz" },
                { sd::tiltDetailHiIndex, "Detail tilt high", "Percentage points added to Detail above 2 kHz" },
                { sd::tiltAttackLoIndex, "Attack tilt low", "Octaves of time for Attack below 500 Hz (higher is slower)" },
                { sd::tiltAttackHiIndex, "Attack tilt high", "Octaves of time for Attack above 2 kHz" },
                { sd::tiltReleaseLoIndex, "Release tilt low", "Octaves of time for Release below 500 Hz" },
                { sd::tiltReleaseHiIndex, "Release tilt high", "Octaves of time for Release above 2 kHz" } };
            const S rightCol[] {
                { sd::lowHzIndex, "Window low", "Lowest frequency the detector acts on (the program itself is never filtered)" },
                { sd::highHzIndex, "Window high", "Highest frequency the detector acts on" },
                { sd::wetTrimDbIndex, "Wet trim", "Level of the processed signal only, before Mix" },
                { sd::outDbIndex, "Output", "Final output gain" } };
            for (const auto& s : left)
            {
                addSlider ({ lx, y, colW, 30.0f }, s.p, s.label, s.tip);
                hits.back().overlay = true;
                y += 32.0f;
            }
            y = tiltRect.getY() + 34.0f;
            for (const auto& s : rightCol)
            {
                addSlider ({ rx, y, colW, 30.0f }, s.p, s.label, s.tip);
                hits.back().overlay = true;
                y += 32.0f;
            }
            addChip ({ tiltRect.getRight() - 84.0f, tiltRect.getY() + 6.0f, 72.0f, 22.0f }, Act::tilt, "Close", "Close this drawer", false);
            hits.back().overlay = true;
        }
        if (focusHit >= static_cast<int> (hits.size()))
            focusHit = -1;
    }

    juce::String MrSootherView::keyStatusText() const
    {
        const auto ks = keyStatusNow();
        switch (ks)
        {
            case sd::KeyStatus::missing:          return "Choose a key";
            case sd::KeyStatus::connectedSilent:  return "Key connected, silent";
            case sd::KeyStatus::connectedActive:  return "Key active";
            case sd::KeyStatus::internal:         break;
        }
        return "Detecting on this track";
    }

    sd::KeyStatus MrSootherView::keyStatusNow() const noexcept
    {
        if (param (sd::keyModeIndex) < 0.5f)
            return sd::KeyStatus::internal;
        if (previewActive && previewKeyForced)
            return previewKey;
        if (previewActive)
            return sd::KeyStatus::connectedActive;
        return tel.keyStatus == sd::KeyStatus::internal ? sd::KeyStatus::missing : tel.keyStatus;
    }

    juce::String MrSootherView::valueText (int paramIndex, float value) const
    {
        const auto* sp = specAt (paramIndex);
        if (sp == nullptr)
            return {};
        if (paramIndex == sd::maxCutDbIndex)
            return value <= 0.0f ? juce::String ("Off") : juce::String (value, 1) + " dB";
        if (dsp::choiceCount (*sp) > 0)
            return juce::String::fromUTF8 (dsp::choiceName (*sp, value).c_str());
        const juce::String unit = sp->unit;
        if (unit == "Hz") return formatHz (value);
        if (unit == "%") return juce::String (juce::roundToInt (value)) + "%";
        if (unit == "ms") return juce::String (value, value < 10.0f ? 1 : 0) + " ms";
        if (unit == "dB") return signedDb (value);
        if (unit == "oct") return signedDb (value, 2) + " oct";
        if (unit == "dB/oct") return juce::String (juce::roundToInt (value)) + " dB/oct";
        return juce::String (value, 2);
    }

    void MrSootherView::applyDragValue (const Hit& h, float normalized, bool)
    {
        const auto* sp = specAt (h.param);
        if (sp == nullptr)
            return;
        double v = fromNorm (*sp, normalized);
        if (h.param == sd::maxCutDbIndex && v < 0.05)
            v = 0.0;
        else if (h.param == sd::maxCutDbIndex && v < 0.1)
            v = 0.1;
        const juce::String unit (sp->unit);
        if (unit == "%" || unit == "dB/oct")
            v = std::round (v);
        else if (unit == "dB" || unit == "oct")
            v = std::round (v * 10.0) / 10.0;
        setParam (h.param, static_cast<float> (v), false);
    }

    // =========================================================================================
    // Drawing
    void MrSootherView::paint (juce::Graphics& g)
    {
        updateMap();
        g.fillAll (colour::canvas);
        juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::scale (map.s).translated (map.ox, map.oy));

        // panels
        auto panel = [&] (juce::Rectangle<float> r, juce::Colour fill)
        {
            if (r.isEmpty()) return;
            g.setColour (fill);
            g.fillRoundedRectangle (r, 8.0f);
            g.setColour (colour::line);
            g.drawRoundedRectangle (r.reduced (0.5f), 8.0f, 1.0f);
        };
        panel ({ 8.0f, 4.0f, 944.0f, 40.0f }, colour::panel);
        if (! drawerRect.isEmpty())
            panel (drawerRect, colour::panel);
        panel (canvasRect, colour::raised);
        panel (rightPanel.expanded (4.0f), colour::panel);
        if (! monitorRect.isEmpty())
            panel (monitorRect, colour::panel);
        const float x0 = uiSt.presetDrawerOpen ? 262.0f : 12.0f;
        panel ({ x0 - 4.0f, 336.0f, 948.0f - x0 + 8.0f, 66.0f }, colour::panel);
        panel ({ x0 - 4.0f, 402.0f, 948.0f - x0 + 8.0f, 112.0f }, colour::panel);

        paintHeaderTexts (g);
        paintCanvas (g);
        paintMonitor (g);
        paintPresetStudio (g);
        paintRoutingTexts (g);

        for (int i = 0; i < static_cast<int> (hits.size()); ++i)
            if (! hits[static_cast<size_t> (i)].overlay)
                paintHit (g, hits[static_cast<size_t> (i)], i);
        if (tiltOpen)
        {
            paintTiltDrawer (g);
            for (int i = 0; i < static_cast<int> (hits.size()); ++i)
                if (hits[static_cast<size_t> (i)].overlay)
                    paintHit (g, hits[static_cast<size_t> (i)], i);
        }
    }

    void MrSootherView::paintHeaderTexts (juce::Graphics& g)
    {
        g.setColour (colour::text);
        drawFit (g, "Mr. Soother", { 14.0f, 6.0f, 108.0f, 22.0f }, juce::Justification::centredLeft, 16.0f, Weight::semibold, map.s, 9.0f);
        g.setColour (readableOn (colour::panel));
        if (map.s >= 0.9f)
            drawFit (g, "Adaptive resonance control", { 14.0f, 25.0f, 108.0f, 14.0f }, juce::Justification::centredLeft, 9.5f, Weight::regular, map.s, 7.5f);
        if (bypassed)
        {
            g.setColour (colour::warning);
            drawFit (g, "Bypassed", { 664.0f, 8.0f, 62.0f, 32.0f }, juce::Justification::centred, 11.0f, Weight::semibold, map.s, 8.5f);
        }
    }

    void MrSootherView::paintRoutingTexts (juce::Graphics& g)
    {
        for (const auto& h : hits)
        {
            if (h.kind != Kind::label)
                continue;
            if (h.act == Act::keyChoice)
            {
                const auto ks = keyStatusNow();
                juce::Colour c = colour::textDim;
                if (ks == sd::KeyStatus::missing) c = colour::warning;
                else if (ks == sd::KeyStatus::connectedActive) c = colour::success;
                g.setColour (contentOn (c, colour::panel));
                drawFit (g, h.text, h.r, juce::Justification::centredLeft, 11.0f, Weight::semibold, map.s, 8.5f);
            }
            else if (h.text == "latency")
            {
                const int lat = previewActive ? sd::latencyFor (48000.0, param (sd::lowLatencyIndex) >= 0.5f) : tel.latencySamples;
                const double ms = previewActive ? 1000.0 * lat / 48000.0 : static_cast<double> (tel.latencyMs);
                g.setColour (readableOn (colour::panel));
                drawFit (g, lat == 0 ? juce::String ("Latency 0 samples (tracking)") : "Latency " + juce::String (lat) + " samples (" + juce::String (ms, 1) + " ms)",
                         h.r, juce::Justification::centredLeft, 10.5f, Weight::regular, map.s, 8.5f);
            }
            else if (h.text == "hint")
            {
                g.setColour (readableOn (colour::panel));
                drawFit (g, "Select a band node or chip, or double-click the plot to add one. Delete removes the selected band.", h.r, juce::Justification::centredLeft, 11.0f, Weight::regular, map.s, 8.5f);
            }
        }
        if (! isCompact())
        {
            g.setColour (readableOn (colour::panel));
            const bool full = bandsInUse() >= sd::bandCount;
            const float x0 = uiSt.presetDrawerOpen ? 262.0f : 12.0f;
            drawFit (g, juce::String (bandsInUse()) + (full ? " of 8 (full)" : " of 8 bands"), { x0 + 318.0f, 340.0f, 90.0f, 24.0f }, juce::Justification::centredLeft, 10.5f, Weight::regular, map.s, 8.5f);
        }
    }

    void MrSootherView::paintHit (juce::Graphics& g, const Hit& h, int index)
    {
        const bool hovering = index == hoverHit;
        const bool pressed = index == pressedHit;
        const bool focused = index == focusHit && hasKeyboardFocus (false);
        const auto b = h.r;
        if (h.kind == Kind::label)
            return;

        if (h.kind == Kind::chip || h.kind == Kind::seg)
        {
            const bool forcedLL = h.kind == Kind::seg && ! h.enabled && h.on;
            juce::Colour fill = pressed ? colour::controlDown : (hovering && h.enabled ? colour::controlHover : colour::control);
            juce::Colour stroke = colour::line;
            juce::Colour ink = h.enabled ? colour::text : colour::textDim;
            if (h.act == Act::presetRow)
            {
                fill = h.on ? colour::accentSoft : (hovering ? colour::controlHover : colour::panel);
                stroke = h.on ? accentOn (colour::panel, 3.0) : colour::hairline;
            }
            else if (h.act == Act::presetStar)
            {
                fill = juce::Colour();
                stroke = juce::Colour();
                ink = h.on ? colour::warning : colour::textDim;
            }
            else if (h.on && ! forcedLL)
            {
                fill = colour::accent;
                stroke = colour::accent;
                ink = textOnColour (fill);
            }
            else if (forcedLL)
            {
                fill = colour::controlHover;
                ink = colour::textDim;
            }
            if (h.dim && ! h.on)
                ink = colour::textDim;
            if (h.act == Act::power)
            {
                fill = h.on ? colour::accent : colour::danger;
                stroke = fill;
                ink = textOnColour (fill);
            }
            const float rad = (h.act == Act::presetRow || h.act == Act::presetStar) ? 5.0f : 7.0f;
            const auto body = b.reduced (0.5f);
            if (fill.getAlpha() > 0)
            {
                g.setColour (fill);
                roundedRect (g, body, rad, h.seg, true);
            }
            if (stroke.getAlpha() > 0)
            {
                g.setColour (stroke);
                roundedRect (g, body, rad, h.seg, false);
            }
            if (focused)
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (body.reduced (1.5f), rad, 2.0f);
            }
            g.setColour (ink);
            if (h.act == Act::prev || h.act == Act::next)
            {
                const float dir = h.act == Act::prev ? -1.0f : 1.0f;
                juce::Path p;
                const float cx = b.getCentreX(), cy = b.getCentreY();
                p.startNewSubPath (cx - dir * 3.0f, cy - 6.0f);
                p.lineTo (cx + dir * 3.0f, cy);
                p.lineTo (cx - dir * 3.0f, cy + 6.0f);
                g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            else if (h.act == Act::presetMenu)
            {
                drawFit (g, h.text, b.withTrimmedLeft (12.0f).withTrimmedRight (26.0f), juce::Justification::centredLeft, 14.0f, Weight::medium, map.s, 8.5f);
                juce::Path c;
                c.startNewSubPath (b.getRight() - 22.0f, b.getCentreY() - 2.0f);
                c.lineTo (b.getRight() - 17.0f, b.getCentreY() + 3.0f);
                c.lineTo (b.getRight() - 12.0f, b.getCentreY() - 2.0f);
                g.setColour (colour::textDim);
                g.strokePath (c, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
            else if (h.act == Act::power)
            {
                const float cx = b.getX() + 18.0f, cy = b.getCentreY();
                juce::Path p;
                p.addCentredArc (cx, cy, 7.0f, 7.0f, 0.0f, 0.69f, kPi * 2.0f - 0.69f, true);
                p.startNewSubPath (cx, cy - 9.0f);
                p.lineTo (cx, cy);
                g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                drawFit (g, h.text, b.withTrimmedLeft (30.0f).withTrimmedRight (4.0f), juce::Justification::centred, 13.0f, Weight::semibold, map.s, 8.5f);
            }
            else if (h.act == Act::presetRow)
            {
                g.setColour (h.on ? colour::text : colour::text);
                drawFit (g, h.text, b.withTrimmedLeft (8.0f).withTrimmedRight (28.0f), juce::Justification::centredLeft, 12.0f, h.on ? Weight::semibold : Weight::regular, map.s, 8.5f);
            }
            else if (h.act == Act::presetStar)
                drawFit (g, h.text, b, juce::Justification::centred, 14.0f, Weight::regular, map.s, 9.0f);
            else if (h.act == Act::bandSelect)
            {
                if (h.dim && ! h.on)
                {
                    g.setColour (colour::textDim);
                    g.drawRoundedRectangle (b.reduced (3.0f), 5.0f, 1.0f);
                }
                else if (! h.on)
                {
                    g.setColour (bandColour (h.arg));
                    g.fillRoundedRectangle (b.reduced (3.0f).removeFromBottom (3.0f), 1.5f);
                }
                g.setColour (ink);
                drawFit (g, h.text, b, juce::Justification::centred, 12.0f, Weight::semibold, map.s, 8.5f);
            }
            else
                drawFit (g, h.text, b.reduced (4.0f, 0.0f), juce::Justification::centred, h.act == Act::category ? 10.5f : 12.5f, Weight::semibold, map.s, 8.5f);
            return;
        }

        if (h.kind == Kind::dial)
        {
            const auto* sp = specAt (h.param);
            if (sp == nullptr)
                return;
            const float v = param (h.param);
            const double n = toNorm (*sp, v);
            const float cx = b.getCentreX(), cy = b.getY() + 30.0f, rr = 26.0f;
            const float a0 = kPi * 0.75f, a1 = kPi * 2.25f, aV = a0 + static_cast<float> (n) * (a1 - a0);
            juce::Path track, value;
            track.addCentredArc (cx, cy, rr, rr, 0.0f, a0, a1, true);
            value.addCentredArc (cx, cy, rr, rr, 0.0f, a0, aV, true);
            g.setColour (hovering || pressed ? colour::controlHover : colour::control);
            g.fillEllipse (cx - rr + 5.0f, cy - rr + 5.0f, (rr - 5.0f) * 2.0f, (rr - 5.0f) * 2.0f);
            g.setColour (colour::lineStrong);
            g.strokePath (track, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (accentOn (colour::panel, 3.0));
            g.strokePath (value, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            const float ang = aV - kPi * 0.5f;
            g.setColour (colour::text);
            g.drawLine (cx + (rr - 17.0f) * std::cos (ang), cy + (rr - 17.0f) * std::sin (ang), cx + (rr - 8.0f) * std::cos (ang), cy + (rr - 8.0f) * std::sin (ang), 2.2f);
            if (focused)
            {
                g.setColour (colour::accent);
                g.drawEllipse (cx - rr - 3.0f, cy - rr - 3.0f, (rr + 3.0f) * 2.0f, (rr + 3.0f) * 2.0f, 2.0f);
            }
            g.setColour (colour::text);
            drawFit (g, h.text, { b.getX(), b.getY() + 62.0f, b.getWidth(), 16.0f }, juce::Justification::centred, 12.0f, Weight::semibold, map.s, 8.5f);
            g.setColour (readableOn (colour::panel));
            drawFit (g, valueText (h.param, v), { b.getX(), b.getY() + 79.0f, b.getWidth(), 15.0f }, juce::Justification::centred, 11.5f, Weight::regular, map.s, 8.5f, true);
            return;
        }

        if (h.kind == Kind::slider)
        {
            const auto* sp = specAt (h.param);
            if (sp == nullptr)
                return;
            const float v = param (h.param);
            const double n = toNorm (*sp, v);
            const bool centred = sp->min < 0.0f && sp->max > 0.0f;
            g.setColour (h.dim ? colour::textDim : colour::text);
            drawFit (g, h.text, { b.getX(), b.getY(), b.getWidth() * 0.6f, 14.0f }, juce::Justification::centredLeft, 10.5f, Weight::semibold, map.s, 8.5f);
            g.setColour (h.dim ? colour::textDim : readableOn (colour::panel));
            drawFit (g, valueText (h.param, v), { b.getX() + b.getWidth() * 0.5f, b.getY(), b.getWidth() * 0.5f, 14.0f }, juce::Justification::centredRight, 10.5f, Weight::regular, map.s, 8.5f, true);
            const float ty = b.getBottom() - 9.0f;
            const float tx0 = b.getX() + 2.0f, tx1 = b.getRight() - 2.0f;
            g.setColour (colour::lineStrong);
            g.fillRoundedRectangle (tx0, ty - 2.0f, tx1 - tx0, 4.0f, 2.0f);
            const float vx = tx0 + static_cast<float> (n) * (tx1 - tx0);
            const float fromX = centred ? tx0 + static_cast<float> (toNorm (*sp, 0.0)) * (tx1 - tx0) : tx0;
            g.setColour (h.dim ? colour::textDim : accentOn (colour::panel, 3.0));
            g.fillRoundedRectangle (std::min (fromX, vx), ty - 2.0f, std::abs (vx - fromX), 4.0f, 2.0f);
            g.setColour (hovering || pressed ? colour::text : (h.dim ? colour::textDim : colour::text));
            g.fillEllipse (vx - 5.0f, ty - 5.0f, 10.0f, 10.0f);
            if (focused)
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (b.reduced (0.5f), 4.0f, 1.5f);
            }
        }
    }

    // ---- the plot
    void MrSootherView::paintCanvas (juce::Graphics& g)
    {
        const auto grid = gridRect();
        const bool compact = isCompact();
        g.saveState();
        g.reduceClipRegion (canvasRect.toNearestInt());

        // dB grid and labels
        const double range = rangeDb();
        g.setColour (colour::hairline);
        g.fillRect (grid.getX(), grid.getCentreY() - 0.5f, grid.getWidth(), 1.0f);
        const int steps = 2;
        for (int i = -steps; i <= steps; ++i)
        {
            if (i == 0) continue;
            const float y = dbToY (range * i / steps);
            g.setColour (colour::hairline);
            g.fillRect (grid.getX(), y - 0.5f, grid.getWidth(), 1.0f);
        }
        g.setColour (readableOn (colour::raised));
        for (int i = -steps; i <= steps; ++i)
        {
            const double db = range * i / steps;
            drawFit (g, (db > 0 ? "+" : "") + juce::String (juce::roundToInt (db)).replace ("-", minusChar()), { canvasRect.getX() + 2.0f, dbToY (db) - 7.0f, 30.0f, 14.0f },
                     juce::Justification::centredRight, 10.0f, Weight::regular, map.s, 8.0f, true);
        }
        // frequency grid
        for (const double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0 })
        {
            const float x = freqToX (f);
            g.setColour (colour::hairline);
            g.fillRect (x - 0.5f, grid.getY(), 1.0f, grid.getHeight());
            if (compact && (f == 50.0 || f == 200.0 || f == 5000.0))
                continue;
            g.setColour (readableOn (colour::raised));
            drawFit (g, formatShortHz (f), { x - 20.0f, grid.getBottom() + 3.0f, 40.0f, 14.0f }, juce::Justification::centred, 10.0f, Weight::regular, map.s, 8.0f, true);
        }

        paintSpectrum (g, grid);
        paintCurves (g, grid);
        paintNodes (g, grid);
        if (bypassed)
        {
            g.setColour (colour::canvas.withAlpha (0.42f));
            g.fillRect (grid);
            g.setColour (colour::warning);
            drawFit (g, "Bypassed: the insert is skipped, the signal passes through delay-aligned", { grid.getX() + 20.0f, grid.getCentreY() - 40.0f, grid.getWidth() - 40.0f, 20.0f },
                     juce::Justification::centred, 12.0f, Weight::semibold, map.s, 8.5f);
        }

        // legend and hover readout
        {
            float lx = canvasRect.getX() + 40.0f;
            const float ly = canvasRect.getY() + 5.0f;
            auto key = [&] (juce::Colour c, const juce::String& text, float w)
            {
                g.setColour (c);
                g.fillRoundedRectangle (lx, ly + 6.0f, 14.0f, 4.0f, 2.0f);
                g.setColour (readableOn (colour::raised));
                drawFit (g, text, { lx + 18.0f, ly, w, 16.0f }, juce::Justification::centredLeft, 10.0f, Weight::regular, map.s, 8.0f);
                lx += w + 26.0f;
            };
            if (! compact)
            {
                key (accentOn (colour::raised, 3.0), "Sensitivity", 58.0f);
                key (contentOn (colour::warning, colour::raised), "Cut", 22.0f);
                key (colour::textDim, "Input", 32.0f);
            }
            if (hoverInCanvas && drag == Drag::none)
            {
                const double f = xToFreq (hoverPos.x);
                const double db = yToDb (hoverPos.y);
                const int pt = juce::jlimit (0, kPts - 1, juce::roundToInt (static_cast<float> (std::log (f / 20.0) / std::log (1000.0)) * (kPts - 1)));
                const juce::String text = formatHz (f) + "   sens " + signedDb (sd::sensitivityDbAt (*model, f, 0)) + " dB   cut " + juce::String (smoothCut0[static_cast<size_t> (pt)], 1) + " dB   cursor " + signedDb (db) + " dB";
                g.setColour (colour::text);
                drawFit (g, text, { canvasRect.getRight() - 300.0f, ly, 294.0f, 16.0f }, juce::Justification::centredRight, 10.5f, Weight::regular, map.s, 8.5f, true);
            }
        }
        g.restoreState();
    }

    void MrSootherView::paintSpectrum (juce::Graphics& g, juce::Rectangle<float> grid)
    {
        auto build = [&] (const std::array<float, kPts>& data, juce::Path& path, bool closed)
        {
            for (int i = 0; i < kPts; ++i)
            {
                const float f = static_cast<float> (sd::pointFrequency (i));
                const float x = freqToX (f);
                const float lv = juce::jlimit (-90.0f, 0.0f, data[static_cast<size_t> (i)]);
                const float y = grid.getBottom() - (lv + 90.0f) / 90.0f * grid.getHeight() * 0.82f;
                if (i == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            if (closed)
            {
                path.lineTo (grid.getRight(), grid.getBottom());
                path.lineTo (grid.getX(), grid.getBottom());
                path.closeSubPath();
            }
        };
        juce::Path fill0, line1;
        build (smoothIn0, fill0, true);
        g.setColour (colour::textDim.withAlpha (0.22f));
        g.fillPath (fill0);
        g.setColour (colour::textDim.withAlpha (0.7f));
        juce::Path edge0;
        build (smoothIn0, edge0, false);
        g.strokePath (edge0, juce::PathStrokeType (1.0f));
        if (param (sd::stereoModeIndex) >= 0.5f || param (sd::linkIndex) < 99.5f)
        {
            build (smoothIn1, line1, false);
            g.setColour (contentOn (colour::band4, colour::raised).withAlpha (0.55f));
            g.strokePath (line1, juce::PathStrokeType (1.0f));
        }
    }

    void MrSootherView::paintCurves (juce::Graphics& g, juce::Rectangle<float> grid)
    {
        const float zeroY = grid.getCentreY();
        // outside of the detector window the plot is dimmed
        const float lx = freqToX (std::min (param (sd::lowHzIndex), param (sd::highHzIndex)));
        const float hx = freqToX (std::max (param (sd::lowHzIndex), param (sd::highHzIndex)));
        g.setColour (colour::canvas.withAlpha (0.55f));
        if (lx > grid.getX()) g.fillRect (grid.getX(), grid.getY(), lx - grid.getX(), grid.getHeight());
        if (hx < grid.getRight()) g.fillRect (hx, grid.getY(), grid.getRight() - hx, grid.getHeight());
        // window edges
        const auto edgeCol = accentOn (colour::raised, 3.0);
        for (const float x : { lx, hx })
        {
            g.setColour (edgeCol);
            const float dash[] { 4.0f, 3.0f };
            g.drawDashedLine (juce::Line<float> (x, grid.getY(), x, grid.getBottom()), dash, 2, 1.2f);
            juce::Path tri;
            tri.addTriangle (x - 5.0f, grid.getY(), x + 5.0f, grid.getY(), x, grid.getY() + 8.0f);
            g.fillPath (tri);
        }
        windowLowHandle = { lx - 6.0f, grid.getY(), 12.0f, grid.getHeight() };
        windowHighHandle = { hx - 6.0f, grid.getY(), 12.0f, grid.getHeight() };

        // live cut (positive attenuation drawn downward from the 0 dB line)
        juce::Path cut, cutLine1;
        for (int i = 0; i < kPts; ++i)
        {
            const float x = freqToX (sd::pointFrequency (i));
            const float c = std::max (smoothCut0[static_cast<size_t> (i)], smoothCut1[static_cast<size_t> (i)]);
            const float y = juce::jlimit (grid.getY(), grid.getBottom(), zeroY + c / static_cast<float> (rangeDb()) * grid.getHeight() * 0.5f);
            if (i == 0) cut.startNewSubPath (x, zeroY);
            cut.lineTo (x, y);
        }
        cut.lineTo (grid.getRight(), zeroY);
        cut.closeSubPath();
        const auto cutCol = contentOn (colour::warning, colour::raised);
        g.setColour (cutCol.withAlpha (0.38f));
        g.fillPath (cut);
        g.setColour (cutCol);
        g.strokePath (cut, juce::PathStrokeType (1.4f));

        // sensitivity curve (what the detector listens for)
        juce::Path sens;
        for (size_t i = 0; i < sensCurve.size(); ++i)
        {
            const float x = freqToX (sensCurveFreq[i]);
            const float y = juce::jlimit (grid.getY(), grid.getBottom(), dbToY (sensCurve[i]));
            if (i == 0) sens.startNewSubPath (x, y); else sens.lineTo (x, y);
        }
        g.setColour (accentOn (colour::raised, 3.0));
        g.strokePath (sens, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved));
    }

    void MrSootherView::paintNodes (juce::Graphics& g, juce::Rectangle<float>)
    {
        // draw unselected first, selected last, so an overlapping selected node stays reachable
        std::array<int, sd::bandCount> order {};
        int n = 0;
        for (int b = 0; b < sd::bandCount; ++b)
            if (bandOnNow (b) && b != selBand)
                order[static_cast<size_t> (n++)] = b;
        if (selBand >= 0 && bandOnNow (selBand))
            order[static_cast<size_t> (n++)] = selBand;
        for (int k = 0; k < n; ++k)
        {
            const int b = order[static_cast<size_t> (k)];
            const auto p = nodePosition (b);
            const bool sel = b == selBand, hot = b == hoverBand;
            const float r = sel ? 9.0f : 7.5f;
            g.setColour (colour::canvas.withAlpha (0.8f));
            g.fillEllipse (p.x - r - 2.0f, p.y - r - 2.0f, (r + 2.0f) * 2.0f, (r + 2.0f) * 2.0f);
            const auto fill = bandColour (b);
            g.setColour (fill);
            g.fillEllipse (p.x - r, p.y - r, r * 2.0f, r * 2.0f);
            if (sel || hot)
            {
                g.setColour (colour::text);
                g.drawEllipse (p.x - r - 2.5f, p.y - r - 2.5f, (r + 2.5f) * 2.0f, (r + 2.5f) * 2.0f, sel ? 2.0f : 1.2f);
            }
            g.setColour (textOnColour (fill));
            drawFit (g, juce::String (b + 1), { p.x - r, p.y - r, r * 2.0f, r * 2.0f }, juce::Justification::centred, 10.5f, Weight::semibold, map.s, 7.0f);
        }
        if (n == 0)
        {
            g.setColour (readableOn (colour::raised));
            drawFit (g, "No bands yet: double-click the plot to add one", { canvasRect.getX() + 60.0f, canvasRect.getBottom() - 46.0f, canvasRect.getWidth() - 120.0f, 18.0f },
                     juce::Justification::centred, 11.0f, Weight::regular, map.s, 8.5f);
        }
    }

    void MrSootherView::paintMonitor (juce::Graphics& g)
    {
        if (monitorRect.isEmpty())
            return;
        const auto r = monitorRect;
        g.setColour (colour::text);
        drawFit (g, "Mastering Monitor", { r.getX() + 10.0f, r.getY() + 6.0f, r.getWidth() - 20.0f, 18.0f }, juce::Justification::centredLeft, 12.5f, Weight::semibold, map.s, 9.0f);
        // post-output stereo VU
        const float top = r.getY() + 30.0f, bottom = r.getY() + 148.0f;
        for (int ch = 0; ch < 2; ++ch)
        {
            const float x = r.getX() + 14.0f + 38.0f * static_cast<float> (ch);
            g.setColour (colour::meterTrack);
            g.fillRoundedRectangle (x, top, 26.0f, bottom - top, 4.0f);
            const float db = ch == 0 ? vuL : vuR;
            const float n = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
            const float yv = bottom - n * (bottom - top);
            g.setColour (db > -3.0f ? colour::meterHigh : (db > -12.0f ? colour::meterMid : colour::meterLow));
            g.fillRoundedRectangle (x + 3.0f, yv, 20.0f, bottom - yv - 2.0f, 3.0f);
            const float pk = ch == 0 ? tel.peakDbL : tel.peakDbR;
            const float yp = bottom - juce::jlimit (0.0f, 1.0f, (pk + 60.0f) / 60.0f) * (bottom - top);
            g.setColour (colour::text);
            g.fillRect (x + 1.0f, yp, 24.0f, 2.0f);
            g.setColour (readableOn (colour::panel));
            drawFit (g, ch == 0 ? "L" : "R", { x, bottom + 2.0f, 26.0f, 14.0f }, juce::Justification::centred, 10.5f, Weight::semibold, map.s, 8.5f);
        }
        for (const int t : { 0, -6, -12, -24, -48 })
        {
            const float y = bottom - juce::jlimit (0.0f, 1.0f, (static_cast<float> (t) + 60.0f) / 60.0f) * (bottom - top);
            g.setColour (colour::hairline);
            g.fillRect (r.getX() + 12.0f, y, 80.0f, 1.0f);
        }
        // readings
        const float rx = r.getX() + 100.0f;
        g.setColour (readableOn (colour::panel));
        drawFit (g, "Deepest cut", { rx, r.getY() + 28.0f, 116.0f, 14.0f }, juce::Justification::centredLeft, 10.5f, Weight::regular, map.s, 8.5f);
        g.setColour (contentOn (colour::warning, colour::panel));
        drawFit (g, juce::String (tel.deepestCutDb, 1) + " dB", { rx, r.getY() + 42.0f, 116.0f, 26.0f }, juce::Justification::centredLeft, 20.0f, Weight::semibold, map.s, 10.0f, true);
        g.setColour (readableOn (colour::panel));
        drawFit (g, "VU " + juce::String (vuL, 1) + " / " + juce::String (vuR, 1), { rx, r.getY() + 72.0f, 116.0f, 14.0f }, juce::Justification::centredLeft, 10.5f, Weight::regular, map.s, 8.5f, true);
        drawFit (g, "Peak " + juce::String (tel.peakDbL, 1) + " / " + juce::String (tel.peakDbR, 1), { rx, r.getY() + 86.0f, 116.0f, 14.0f }, juce::Justification::centredLeft, 10.5f, Weight::regular, map.s, 8.5f, true);
        const bool clip = tel.clipL || tel.clipR;
        g.setColour (clip ? colour::danger : colour::control);
        g.fillRoundedRectangle (rx, r.getY() + 130.0f, 96.0f, 22.0f, 6.0f);
        g.setColour (clip ? textOnColour (colour::danger) : readableOn (colour::control));
        drawFit (g, clip ? "CLIP" : "No clip", { rx, r.getY() + 130.0f, 96.0f, 22.0f }, juce::Justification::centred, 11.0f, Weight::semibold, map.s, 8.5f);
        // six second reduction history
        const juce::Rectangle<float> hg { r.getX() + 10.0f, r.getY() + 192.0f, r.getWidth() - 20.0f, 44.0f };
        g.setColour (colour::meterTrack);
        g.fillRoundedRectangle (hg, 4.0f);
        const float peak = std::max (3.0f, *std::max_element (tel.reductionHistoryDb.begin(), tel.reductionHistoryDb.end()));
        juce::Path hp;
        hp.startNewSubPath (hg.getX(), hg.getY());
        for (int i = 0; i < sd::historyPoints; ++i)
        {
            const float x = hg.getX() + hg.getWidth() * static_cast<float> (i) / (sd::historyPoints - 1);
            const float y = hg.getY() + juce::jlimit (0.0f, 1.0f, tel.reductionHistoryDb[static_cast<size_t> (i)] / peak) * (hg.getHeight() - 2.0f);
            hp.lineTo (x, y);
        }
        hp.lineTo (hg.getRight(), hg.getY());
        hp.closeSubPath();
        g.setColour (contentOn (colour::warning, colour::meterTrack).withAlpha (0.45f));
        g.fillPath (hp);
        g.setColour (contentOn (colour::warning, colour::meterTrack));
        g.strokePath (hp, juce::PathStrokeType (1.2f));
        g.setColour (readableOn (colour::panel));
        drawFit (g, "Reduction, last 6 s (0 to " + juce::String (juce::roundToInt (std::ceil (peak))) + " dB)", { r.getX() + 10.0f, r.getY() + 174.0f, r.getWidth() - 20.0f, 14.0f }, juce::Justification::centredLeft, 10.0f, Weight::regular, map.s, 8.0f);
        drawFit (g, "Level meters show output level; the cut is not level.", { r.getX() + 10.0f, r.getY() + 238.0f, r.getWidth() - 20.0f, 12.0f }, juce::Justification::centredLeft, 9.0f, Weight::regular, map.s, 7.5f);
    }

    void MrSootherView::paintPresetStudio (juce::Graphics& g)
    {
        if (drawerRect.isEmpty())
            return;
        g.setColour (colour::text);
        drawFit (g, "Preset Studio", { 16.0f, 54.0f, 150.0f, 20.0f }, juce::Justification::centredLeft, 13.5f, Weight::semibold, map.s, 9.0f);
        const auto vis = visiblePresets();
        g.setColour (readableOn (colour::panel));
        drawFit (g, juce::String (static_cast<int> (vis.size())) + " of " + juce::String (static_cast<int> (presetEntries.size())), { 160.0f, 54.0f, 84.0f, 20.0f }, juce::Justification::centredRight, 10.5f, Weight::regular, map.s, 8.5f);
        if (vis.empty())
        {
            g.setColour (readableOn (colour::panel));
            drawFit (g, "No presets match", { 16.0f, 206.0f, 228.0f, 22.0f }, juce::Justification::centred, 12.0f, Weight::regular, map.s, 8.5f);
        }
        if (selectedPresetRow >= 0 && static_cast<size_t> (selectedPresetRow) < presetEntries.size() && ! isCompact())
        {
            const auto& pe = presetEntries[static_cast<size_t> (selectedPresetRow)];
            juce::AttributedString a;
            a.setWordWrap (juce::AttributedString::byWord);
            a.append (pe.group + (pe.readOnly ? " (factory, read-only)" : " (yours)"), font (10.5f), readableOn (colour::panel));
            juce::TextLayout l;
            l.createLayout (a, 228.0f);
            l.draw (g, juce::Rectangle<float> (16.0f, 410.0f, 228.0f, 20.0f));
        }
        if (defaultPresetId.isNotEmpty() && ! isCompact())
        {
            g.setColour (readableOn (colour::panel));
            drawFit (g, "Default: " + defaultPresetId.replace ("mrSoother", ""), { 16.0f, 392.0f + 0.0f, 228.0f, 14.0f }, juce::Justification::centredLeft, 10.0f, Weight::regular, map.s, 8.0f);
        }
    }

    void MrSootherView::paintTiltDrawer (juce::Graphics& g)
    {
        g.setColour (colour::raised);
        g.fillRoundedRectangle (tiltRect, 8.0f);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (tiltRect.reduced (0.5f), 8.0f, 1.2f);
        g.setColour (colour::text);
        drawFit (g, "Frequency tilt, range and gain", { tiltRect.getX() + 16.0f, tiltRect.getY() + 6.0f, 300.0f, 22.0f }, juce::Justification::centredLeft, 13.5f, Weight::semibold, map.s, 9.0f);
        g.setColour (readableOn (colour::raised));
        drawFit (g, "Tilts blend smoothly in log frequency from 500 Hz to 2 kHz.", { tiltRect.getX() + 330.0f, tiltRect.getY() + 8.0f, tiltRect.getWidth() - 430.0f, 18.0f }, juce::Justification::centredLeft, 10.5f, Weight::regular, map.s, 8.0f);
    }

    // =========================================================================================
    // Actions
    void MrSootherView::gesture (int index, bool begin)
    {
        const auto* sp = specAt (index);
        if (sp != nullptr)
            studio.automationGesture (model::AutomationTarget::effectParam, channel(), effectId, sp->id, begin);
    }

    void MrSootherView::doAction (const Hit& h)
    {
        if (! h.enabled && ! (h.kind == Kind::seg && h.param >= 0))
        {
            if (h.act == Act::auditKey)
                studio.setMessage ("Mr. Soother: Key Listen needs an external key. Choose a key track first.");
            return;
        }
        if (h.kind == Kind::seg && h.param >= 0)
        {
            if (! h.enabled)
            {
                studio.setMessage ("Mr. Soother: Quality and Phase are held at Normal and Minimum while Low Latency is on. Your choices are kept.");
                return;
            }
            if (h.param == sd::keyModeIndex && h.arg == 0 && audition == sd::AuditionMode::keyListen)
                setAudition (sd::AuditionMode::normal);
            setChoice (h.param, static_cast<float> (h.arg));
            return;
        }
        if (h.kind == Kind::chip && h.param == sd::lowLatencyIndex)
        {
            const bool turningOn = param (sd::lowLatencyIndex) < 0.5f;
            if (turningOn)
            {
                uiSt.savedQuality = juce::jlimit (0, 2, juce::roundToInt (param (sd::qualityIndex)));
                uiSt.savedPhase = juce::jlimit (0, 1, juce::roundToInt (param (sd::phaseIndex)));
                storeUiState();
            }
            setChoice (sd::lowLatencyIndex, turningOn ? 1.0f : 0.0f);
            studio.setMessage (turningOn ? "Mr. Soother: Low Latency on (0 samples, Normal quality, Minimum phase; your Quality and Phase are kept)."
                                         : "Mr. Soother: Low Latency off, your Quality and Phase are back.");
            return;
        }
        switch (h.act)
        {
            case Act::prev: stepPreset (-1); break;
            case Act::next: stepPreset (1); break;
            case Act::presetMenu: showPresetMenu(); break;
            case Act::undo: studio.undo(); break;
            case Act::redo: studio.redo(); break;
            case Act::slotA: switchAbSlot (0); break;
            case Act::slotB: switchAbSlot (1); break;
            case Act::copyAb: copyAbSlot(); break;
            case Act::power: togglePower(); break;
            case Act::sizeMenu: showScaleMenu(); break;
            case Act::help: showHelp(); break;
            case Act::drawer: setPresetStudioOpen (! uiSt.presetDrawerOpen); break;
            case Act::viewDesk: setMonitorView (false); break;
            case Act::viewMonitor: setMonitorView (true); break;
            case Act::tilt: tiltOpen = ! tiltOpen; relayout(); break;
            case Act::allControls: showAllControls(); break;
            case Act::auditNormal: setAudition (sd::AuditionMode::normal); break;
            case Act::auditDelta: setAudition (audition == sd::AuditionMode::delta ? sd::AuditionMode::normal : sd::AuditionMode::delta); break;
            case Act::auditKey: setAudition (audition == sd::AuditionMode::keyListen ? sd::AuditionMode::normal : sd::AuditionMode::keyListen); break;
            case Act::auditBand:
                if (selBand >= 0)
                {
                    if (auto* fx = liveEffect())
                        sd::setListenBand (*fx, selBand);
                    setAudition (audition == sd::AuditionMode::bandListen ? sd::AuditionMode::normal : sd::AuditionMode::bandListen);
                }
                break;
            case Act::addBand:
            {
                const double f = 1000.0 * std::exp2 (static_cast<double> (bandsInUse()) * 0.9 - 1.5);
                addBandAt (juce::jlimit (60.0, 12000.0, f), 4.0);
                break;
            }
            case Act::removeBand:
                if (selBand >= 0)
                {
                    const int b = selBand;
                    resetBand (b);
                    removeBand (b);
                }
                break;
            case Act::bandOn:
                if (selBand >= 0)
                {
                    const int b = selBand;
                    const bool on = bandOnNow (b);
                    studio.checkpoint();
                    setParam (sd::bandParam (b, sd::bEnabled), on ? 0.0f : 1.0f, false);
                    if (on && audition == sd::AuditionMode::bandListen)
                        setAudition (sd::AuditionMode::normal);
                    relayout();
                }
                break;
            case Act::bandSelect:
                selectBand (h.arg);
                if (audition == sd::AuditionMode::bandListen)
                    if (auto* fx = liveEffect())
                        sd::setListenBand (*fx, selBand);
                break;
            case Act::shapeMenu: showShapeMenu(); break;
            case Act::qualityLock: uiSt.qualityLock = ! uiSt.qualityLock; storeUiState(); relayout(); break;
            case Act::latencyLock: uiSt.lowLatencyLock = ! uiSt.lowLatencyLock; storeUiState(); relayout(); break;
            case Act::clipReset:
                if (auto* fx = liveEffect())
                    sd::resetClip (*fx);
                tel.clipL = tel.clipR = false;
                tel.peakDbL = tel.peakDbR = -120.0f;
                repaint();
                break;
            case Act::rangeMenu: showRangeMenu(); break;
            case Act::presetRow: applyPreset (h.arg, true); relayout(); break;
            case Act::presetStar:
                if (h.arg >= 0 && static_cast<size_t> (h.arg) < presetEntries.size())
                    toggleFavourite (presetEntries[static_cast<size_t> (h.arg)].id);
                break;
            case Act::category: categoryIndex = h.arg; presetScroll = 0; relayout(); break;
            case Act::presetSave: promptSavePreset (false); break;
            case Act::presetRename: promptSavePreset (true); break;
            case Act::presetDelete: deleteUserPreset(); break;
            case Act::presetDefault: setDefaultPreset(); break;
            case Act::presetRestore: restorePreset(); break;
            case Act::presetCommit: commitPreview(); break;
            case Act::presetCancel: cancelPreview(); relayout(); break;
            case Act::keyChoice: case Act::searchClear: case Act::none: break;
        }
    }

    // =========================================================================================
    // Mouse and keyboard
    void MrSootherView::mouseMove (const juce::MouseEvent& e)
    {
        const auto p = toDesign (e.position);
        const int idx = hitIndexAt (p);
        const int node = canvasRect.contains (p) && ! (tiltOpen && tiltRect.contains (p)) ? hitNode (p) : -1;
        const bool inCanvas = canvasRect.contains (p) && idx < 0 && ! (tiltOpen && tiltRect.contains (p));
        if (idx != hoverHit || node != hoverBand || inCanvas != hoverInCanvas || inCanvas)
        {
            hoverHit = idx;
            hoverBand = node;
            hoverInCanvas = inCanvas;
            hoverPos = p;
            repaint();
        }
        if (inCanvas)
        {
            const bool onEdge = windowLowHandle.contains (p) || windowHighHandle.contains (p);
            setMouseCursor (onEdge ? juce::MouseCursor::LeftRightResizeCursor : (node >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::CrosshairCursor));
        }
        else
            setMouseCursor (idx >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }

    void MrSootherView::mouseExit (const juce::MouseEvent&)
    {
        hoverHit = -1;
        hoverBand = -1;
        hoverInCanvas = false;
        repaint();
    }

    void MrSootherView::mouseDown (const juce::MouseEvent& e)
    {
        grabKeyboardFocus();
        if (entry != nullptr)
            return;
        const auto p = toDesign (e.position);
        dragStart = p;
        const int idx = hitIndexAt (p);
        if (tiltOpen && ! tiltRect.contains (p))
        {
            tiltOpen = false;
            relayout();
            return;
        }
        if (idx >= 0)
        {
            const auto h = hits[static_cast<size_t> (idx)];
            focusHit = idx;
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
                pressedHit = idx;
                dragStartNorm = static_cast<float> (toNorm (*sp, param (h.param)));
                beginGesture (h.param, true);
                dragGesture = true;
                if (h.kind == Kind::slider && ! e.mods.isShiftDown())
                {
                    const float n = juce::jlimit (0.0f, 1.0f, (p.x - h.r.getX() - 2.0f) / std::max (1.0f, h.r.getWidth() - 4.0f));
                    dragStartNorm = n;
                    applyDragValue (h, n, false);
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
        if (! canvasRect.contains (p))
            return;
        if (windowLowHandle.contains (p) || windowHighHandle.contains (p))
        {
            const bool low = std::abs (p.x - windowLowHandle.getCentreX()) <= std::abs (p.x - windowHighHandle.getCentreX());
            drag = low ? Drag::windowLow : Drag::windowHigh;
            const int pi = low ? sd::lowHzIndex : sd::highHzIndex;
            beginGesture (pi, true);
            dragGesture = true;
            return;
        }
        const int node = hitNode (p);
        if (node >= 0)
        {
            selectBand (node);
            drag = Drag::node;
            dragBand = node;
            const auto np = nodePosition (node);
            dragStartFreqNorm = static_cast<float> (std::log (bandValue (node, sd::bFreq) / 20.0) / std::log (1000.0));
            dragStartSens = bandValue (node, sd::bSens);
            dragStart = p;
            (void) np;
            studio.checkpoint();
            gesture (sd::bandParam (node, sd::bFreq), true);
            gesture (sd::bandParam (node, sd::bSens), true);
            dragGesture = true;
            if (audition == sd::AuditionMode::bandListen)
                if (auto* fx = liveEffect())
                    sd::setListenBand (*fx, node);
            relayout();
            return;
        }
        selectBand (-1);
    }

    void MrSootherView::mouseDrag (const juce::MouseEvent& e)
    {
        const auto p = toDesign (e.position);
        const float fine = e.mods.isShiftDown() ? 0.1f : 1.0f;
        if (drag == Drag::control && dragHit >= 0 && static_cast<size_t> (dragHit) < hits.size())
        {
            const auto h = hits[static_cast<size_t> (dragHit)];
            float n;
            if (h.kind == Kind::dial)
                n = dragStartNorm + (dragStart.y - p.y) / 160.0f * fine;
            else if (e.mods.isShiftDown())
                n = dragStartNorm + (p.x - dragStart.x) / std::max (1.0f, h.r.getWidth() - 4.0f) * 0.1f;
            else
                n = (p.x - h.r.getX() - 2.0f) / std::max (1.0f, h.r.getWidth() - 4.0f);
            applyDragValue (h, juce::jlimit (0.0f, 1.0f, n), false);
            repaint();
            return;
        }
        if (drag == Drag::windowLow || drag == Drag::windowHigh)
        {
            const double f = juce::jlimit (20.0, 20000.0, xToFreq (p.x));
            setParam (drag == Drag::windowLow ? sd::lowHzIndex : sd::highHzIndex, static_cast<float> (std::round (f)), false);
            repaint();
            return;
        }
        if (drag == Drag::node && dragBand >= 0)
        {
            const float nx = dragStartFreqNorm + (p.x - dragStart.x) / std::max (1.0f, gridRect().getWidth()) * fine;
            const double f = 20.0 * std::pow (1000.0, juce::jlimit (0.0f, 1.0f, nx));
            const double dsens = (yToDb (p.y) - yToDb (dragStart.y)) * fine;
            const int shape = juce::roundToInt (bandValue (dragBand, sd::bShape));
            const bool usesSens = shape <= static_cast<int> (sd::Shape::highShelf) || shape == static_cast<int> (sd::Shape::tilt);
            std::vector<std::pair<int, float>> ch { { sd::bandParam (dragBand, sd::bFreq), static_cast<float> (f) } };
            if (usesSens)
                ch.push_back ({ sd::bandParam (dragBand, sd::bSens), static_cast<float> (juce::jlimit (-12.0, 12.0, static_cast<double> (dragStartSens) + dsens)) });
            setParams (ch, false);
            hoverPos = p;
            repaint();
        }
    }

    void MrSootherView::mouseUp (const juce::MouseEvent&)
    {
        if (dragGesture)
        {
            if (drag == Drag::control && dragHit >= 0 && static_cast<size_t> (dragHit) < hits.size())
                gesture (hits[static_cast<size_t> (dragHit)].param, false);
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
        pressedHit = -1;
        repaint();
    }

    void MrSootherView::mouseDoubleClick (const juce::MouseEvent& e)
    {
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
        if (! canvasRect.contains (p))
            return;
        const int node = hitNode (p);
        if (node >= 0)
        {
            resetBand (node);
            studio.setMessage ("Mr. Soother: band " + juce::String (node + 1) + " reset to its slot defaults.");
            return;
        }
        const auto g = gridRect();
        if (g.contains (p) && ! windowLowHandle.contains (p) && ! windowHighHandle.contains (p))
            addBandAt (xToFreq (p.x), yToDb (p.y));
    }

    void MrSootherView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
    {
        const auto p = toDesign (e.position);
        const float d = std::abs (w.deltaY) > 0.0f ? w.deltaY : w.deltaX;
        if (uiSt.presetDrawerOpen && drawerRect.contains (p))
        {
            presetScroll -= d > 0 ? 1 : (d < 0 ? -1 : 0);
            relayout();
            return;
        }
        const int idx = hitIndexAt (p);
        if (idx >= 0 && (hits[static_cast<size_t> (idx)].kind == Kind::dial || hits[static_cast<size_t> (idx)].kind == Kind::slider))
        {
            const auto h = hits[static_cast<size_t> (idx)];
            if (const auto* sp = specAt (h.param))
            {
                const float step = (e.mods.isShiftDown() ? 0.002f : 0.02f) * (d > 0 ? 1.0f : -1.0f);
                beginGesture (h.param, true);
                applyDragValue (h, juce::jlimit (0.0f, 1.0f, static_cast<float> (toNorm (*sp, param (h.param))) + step), false);
                beginGesture (h.param, false);
            }
            return;
        }
        const int node = canvasRect.contains (p) ? hitNode (p) : -1;
        const int band = node >= 0 ? node : (canvasRect.contains (p) ? selBand : -1);
        if (band >= 0 && bandOnNow (band))
        {
            const double q = bandValue (band, sd::bQ) * std::pow (1.08, d > 0 ? 1.0 : -1.0);
            beginGesture (sd::bandParam (band, sd::bQ), true);
            setParam (sd::bandParam (band, sd::bQ), static_cast<float> (juce::jlimit (0.3, 12.0, q)), false);
            beginGesture (sd::bandParam (band, sd::bQ), false);
        }
    }

    bool MrSootherView::keyPressed (const juce::KeyPress& k)
    {
        const auto mods = k.getModifiers();
        const auto c = k.getTextCharacter();
        if (mods.isCommandDown() || mods.isCtrlDown())
        {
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
        if (k == juce::KeyPress::escapeKey)
        {
            if (tiltOpen) { tiltOpen = false; relayout(); return true; }
            if (previewing) { cancelPreview(); relayout(); return true; }
            if (audition != sd::AuditionMode::normal) { setAudition (sd::AuditionMode::normal); return true; }
            focusHit = -1;
            repaint();
            return true;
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
                if (h.kind != Kind::label && (! tiltOpen || h.overlay) && h.enabled)
                    break;
            }
            focusHit = next;
            repaint();
            return true;
        }
        const bool focusOnControl = focusHit >= 0 && static_cast<size_t> (focusHit) < hits.size();
        if (focusOnControl)
        {
            const auto h = hits[static_cast<size_t> (focusHit)];
            if ((h.kind == Kind::dial || h.kind == Kind::slider) && (k == juce::KeyPress::leftKey || k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey || k == juce::KeyPress::downKey))
            {
                if (const auto* sp = specAt (h.param))
                {
                    const float dir = (k == juce::KeyPress::rightKey || k == juce::KeyPress::upKey) ? 1.0f : -1.0f;
                    const float step = (mods.isShiftDown() ? 0.002f : 0.02f) * dir;
                    beginGesture (h.param, true);
                    applyDragValue (h, juce::jlimit (0.0f, 1.0f, static_cast<float> (toNorm (*sp, param (h.param))) + step), false);
                    beginGesture (h.param, false);
                    return true;
                }
            }
            if ((h.kind == Kind::dial || h.kind == Kind::slider) && k == juce::KeyPress::homeKey)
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
            if ((h.kind == Kind::dial || h.kind == Kind::slider) && k == juce::KeyPress::returnKey)
            {
                beginTextEntry (h);
                return true;
            }
        }
        if (selBand >= 0 && bandOnNow (selBand))
        {
            const double octStep = mods.isShiftDown() ? 1.0 / 96.0 : 1.0 / 24.0;
            const double sensStep = mods.isShiftDown() ? 0.1 : 0.5;
            if (k == juce::KeyPress::leftKey)  { nudgeBand (selBand, -octStep, 0.0); return true; }
            if (k == juce::KeyPress::rightKey) { nudgeBand (selBand, octStep, 0.0); return true; }
            if (k == juce::KeyPress::upKey)    { nudgeBand (selBand, 0.0, sensStep); return true; }
            if (k == juce::KeyPress::downKey)  { nudgeBand (selBand, 0.0, -sensStep); return true; }
            if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
            {
                const int b = selBand;
                resetBand (b);
                removeBand (b);
                return true;
            }
        }
        if (c == '+' || c == '=')
        {
            if (onScaleRequested) onScaleRequested (clampScale (currentScale() + 0.25f));
            return true;
        }
        if (c == '-')
        {
            if (onScaleRequested) onScaleRequested (clampScale (currentScale() - 0.25f));
            return true;
        }
        return false;
    }

    juce::String MrSootherView::getTooltip()
    {
        if (hoverHit >= 0 && static_cast<size_t> (hoverHit) < hits.size())
            return hits[static_cast<size_t> (hoverHit)].tip;
        if (hoverBand >= 0)
            return "Band " + juce::String (hoverBand + 1) + ": drag to move, wheel for Q, double-click to reset, Delete to remove. Shift for fine adjustment";
        if (windowLowHandle.contains (hoverPos) || windowHighHandle.contains (hoverPos))
            return "Detector window edge: drag to change. The program itself is never filtered";
        return {};
    }

    // =========================================================================================
    // Timer and model
    void MrSootherView::syncModel()
    {
        if (model == nullptr)
            return;
        if (curveDirty)
        {
            curveDirty = false;
            for (size_t i = 0; i < values.size(); ++i)
                model->setParam (static_cast<int> (i), values[i]);
            for (size_t i = 0; i < sensCurve.size(); ++i)
                sensCurve[i] = sd::sensitivityDbAt (*model, sensCurveFreq[i], 0);
        }
        if (! previewActive)
            return;
        // Plausible readouts for screenshots and tests: a tilted spectrum with a few resonances, and cuts where bands listen.
        const bool missing = keyStatusNow() == sd::KeyStatus::missing || keyStatusNow() == sd::KeyStatus::connectedSilent;
        for (int k = 0; k < kPts; ++k)
        {
            const double f = sd::pointFrequency (k);
            const double lf = std::log2 (f / 1000.0);
            double in0 = -34.0 - 3.2 * std::fabs (lf) + 4.0 * std::sin (k * 0.7) * 0.5;
            double cut = 0.0;
            for (int b = 0; b < sd::bandCount; ++b)
            {
                if (! bandOnNow (b))
                    continue;
                const double bf = bandValue (b, sd::bFreq), bs = bandValue (b, sd::bSens);
                const double w = std::exp (-0.5 * std::pow (std::log2 (f / bf) / (0.6 / std::max (0.3f, bandValue (b, sd::bQ))), 2.0));
                in0 += 9.0 * w;
                if (bs > 0.0)
                    cut += std::min (static_cast<double> (param (sd::maxCutDbIndex) > 0.0f ? param (sd::maxCutDbIndex) : 12.0f), bs * 0.85) * w;
            }
            if (missing || bypassed || param (sd::depthIndex) <= 0.0f)
                cut = 0.0;
            cut *= param (sd::depthIndex) / 60.0;
            cut = std::min (cut, static_cast<double> (param (sd::maxCutDbIndex) > 0.0f ? param (sd::maxCutDbIndex) : 12.0f));
            const double lo = std::min (param (sd::lowHzIndex), param (sd::highHzIndex)), hi = std::max (param (sd::lowHzIndex), param (sd::highHzIndex));
            if (f < lo || f > hi)
                cut = 0.0;
            smoothIn0[static_cast<size_t> (k)] = static_cast<float> (in0);
            smoothIn1[static_cast<size_t> (k)] = static_cast<float> (in0 - 3.0 + 2.0 * std::sin (k * 0.3));
            smoothCut0[static_cast<size_t> (k)] = static_cast<float> (cut);
            smoothCut1[static_cast<size_t> (k)] = static_cast<float> (cut * 0.8);
        }
        float deepest = 0.0f;
        for (int k = 0; k < kPts; ++k)
            deepest = std::max ({ deepest, smoothCut0[static_cast<size_t> (k)], smoothCut1[static_cast<size_t> (k)] });
        tel.deepestCutDb = deepest;
        tel.vuDbL = -17.6f; tel.vuDbR = -18.4f; tel.peakDbL = -6.2f; tel.peakDbR = -6.9f;
        tel.clipL = false; tel.clipR = false;
        vuL = tel.vuDbL; vuR = tel.vuDbR;
        for (int i = 0; i < sd::historyPoints; ++i)
        {
            const float t = static_cast<float> (i) / (sd::historyPoints - 1);
            const float burst = std::max (0.0f, std::sin (t * 23.0f)) * std::max (0.0f, std::sin (t * 7.0f + 1.0f));
            tel.reductionHistoryDb[static_cast<size_t> (i)] = deepest * (0.15f + 0.85f * burst);
        }
        tel.keyStatus = keyStatusNow();
        tel.latencySamples = sd::latencyFor (48000.0, param (sd::lowLatencyIndex) >= 0.5f);
        tel.latencyMs = 1000.0f * static_cast<float> (tel.latencySamples) / 48000.0f;
    }

    void MrSootherView::timerCallback()
    {
        if (! isShowing())
            return;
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
                    const float sv = sanitize (i, *v);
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
        if (! previewActive)
        {
            sd::Telemetry t;
            bool have = false;
            if (const auto* fx = studio.player().builtInEffect (effectId))
            {
                t = sd::readTelemetry (*fx);
                have = true;
                const auto live = sd::auditionMode (*fx);
                if (live != audition)
                {
                    audition = live;   // an engine reset, a preset change or bypass cleared it
                    buildLayout();
                    changed = true;
                }
            }
            const float vmax = std::max (t.vuDbL, t.vuDbR);
            const bool audible = have && vmax > -90.0f;
            liveAudio = audible;
            const float k = audible ? 0.5f : 0.25f;
            for (size_t i = 0; i < static_cast<size_t> (kPts); ++i)
            {
                smoothIn0[i] += ((have ? t.inputSpectrumDb0[i] : -120.0f) - smoothIn0[i]) * k;
                smoothIn1[i] += ((have ? t.inputSpectrumDb1[i] : -120.0f) - smoothIn1[i]) * k;
                smoothCut0[i] += ((have ? t.cutDb0[i] : 0.0f) - smoothCut0[i]) * 0.6f;
                smoothCut1[i] += ((have ? t.cutDb1[i] : 0.0f) - smoothCut1[i]) * 0.6f;
            }
            vuL += (t.vuDbL - vuL) * 0.4f;
            vuR += (t.vuDbR - vuR) * 0.4f;
            const bool keyChanged = t.keyStatus != tel.keyStatus;
            tel = t;
            if (keyChanged)
                buildLayout();
            if (audible || changed || animating())
                repaint();
        }
        else if (changed)
            repaint();
    }
}
