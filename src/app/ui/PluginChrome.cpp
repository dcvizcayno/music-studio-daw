#include "PluginChrome.h"

#include "../EffectPresets.h"
#include "../SetupSettings.h"
#include "../views/EffectPresetView.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        struct BiquadCoeffs
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0;
            double a1 = 0.0, a2 = 0.0;

            [[nodiscard]] double magnitudeSq (double freqHz, double sampleRate) const noexcept
            {
                const double w = 2.0 * std::numbers::pi * freqHz / std::max (1.0, sampleRate);
                const std::complex<double> z1 (std::cos (-w), std::sin (-w));
                const std::complex<double> z2 (std::cos (-2.0 * w), std::sin (-2.0 * w));
                const auto num = b0 + b1 * z1 + b2 * z2;
                const auto den = 1.0 + a1 * z1 + a2 * z2;
                const double d = std::norm (den);
                return d > 1.0e-18 ? (std::norm (num) / d) : 1.0;
            }
        };

        BiquadCoeffs makeHighPass (double sr, double freq, double q) noexcept
        {
            const double w0 = 2.0 * std::numbers::pi * std::clamp (freq, 5.0, sr * 0.48) / sr;
            const double c = std::cos (w0), s = std::sin (w0);
            const double alpha = s / (2.0 * std::max (0.1, q));
            const double a0 = 1.0 + alpha;
            return { (1.0 + c) * 0.5 / a0, -(1.0 + c) / a0, (1.0 + c) * 0.5 / a0, (-2.0 * c) / a0, (1.0 - alpha) / a0 };
        }

        BiquadCoeffs makeLowPass (double sr, double freq, double q) noexcept
        {
            const double w0 = 2.0 * std::numbers::pi * std::clamp (freq, 5.0, sr * 0.48) / sr;
            const double c = std::cos (w0), s = std::sin (w0);
            const double alpha = s / (2.0 * std::max (0.1, q));
            const double a0 = 1.0 + alpha;
            return { (1.0 - c) * 0.5 / a0, (1.0 - c) / a0, (1.0 - c) * 0.5 / a0, (-2.0 * c) / a0, (1.0 - alpha) / a0 };
        }

        BiquadCoeffs makePeak (double sr, double freq, double q, double gainDb) noexcept
        {
            if (std::abs (gainDb) < 1.0e-4)
                return {};
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = 2.0 * std::numbers::pi * std::clamp (freq, 5.0, sr * 0.48) / sr;
            const double c = std::cos (w0), s = std::sin (w0);
            const double alpha = s / (2.0 * std::max (0.1, q));
            const double a0 = 1.0 + alpha / A;
            return { (1.0 + alpha * A) / a0, (-2.0 * c) / a0, (1.0 - alpha * A) / a0, (-2.0 * c) / a0, (1.0 - alpha / A) / a0 };
        }

        BiquadCoeffs makeLowShelf (double sr, double freq, double gainDb) noexcept
        {
            if (std::abs (gainDb) < 1.0e-4)
                return {};
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = 2.0 * std::numbers::pi * std::clamp (freq, 5.0, sr * 0.48) / sr;
            const double c = std::cos (w0), s = std::sin (w0);
            const double alpha = s * 0.5 * std::sqrt (2.0);
            const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;
            const double a0 = (A + 1.0) + (A - 1.0) * c + twoSqrtAAlpha;
            return {
                (A * ((A + 1.0) - (A - 1.0) * c + twoSqrtAAlpha)) / a0,
                (2.0 * A * ((A - 1.0) - (A + 1.0) * c)) / a0,
                (A * ((A + 1.0) - (A - 1.0) * c - twoSqrtAAlpha)) / a0,
                (-2.0 * ((A - 1.0) + (A + 1.0) * c)) / a0,
                ((A + 1.0) + (A - 1.0) * c - twoSqrtAAlpha) / a0
            };
        }

        BiquadCoeffs makeHighShelf (double sr, double freq, double gainDb) noexcept
        {
            if (std::abs (gainDb) < 1.0e-4)
                return {};
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = 2.0 * std::numbers::pi * std::clamp (freq, 5.0, sr * 0.48) / sr;
            const double c = std::cos (w0), s = std::sin (w0);
            const double alpha = s * 0.5 * std::sqrt (2.0);
            const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;
            const double a0 = (A + 1.0) - (A - 1.0) * c + twoSqrtAAlpha;
            return {
                (A * ((A + 1.0) + (A - 1.0) * c + twoSqrtAAlpha)) / a0,
                (-2.0 * A * ((A - 1.0) + (A + 1.0) * c)) / a0,
                (A * ((A + 1.0) + (A - 1.0) * c - twoSqrtAAlpha)) / a0,
                (2.0 * ((A - 1.0) - (A + 1.0) * c)) / a0,
                ((A + 1.0) - (A - 1.0) * c - twoSqrtAAlpha) / a0
            };
        }

        bool paramsMatchMap (const std::vector<dsp::ParamSpec>& specs,
                             const std::map<std::string, float>& a,
                             const std::map<std::string, float>& b) noexcept
        {
            for (const auto& sp : specs)
            {
                const auto ia = a.find (sp.id);
                const auto ib = b.find (sp.id);
                const float va = ia != a.end() ? ia->second : sp.defaultValue;
                const float vb = ib != b.end() ? ib->second : sp.defaultValue;
                if (std::abs (va - vb) > 1.0e-3f)
                    return false;
            }
            return true;
        }
    }

    // ---------------------------------------------------------------------- v5 header/footer widgets
    struct PluginChrome::IconButtonV5 final : public juce::Button
    {
        IconButtonV5 (const juce::String& name, tabler::Icon ic)
            : juce::Button (name), icon (ic)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle (name);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::min (8.0f, r.getHeight() * 0.24f);
            auto bg = down ? colour::controlDown : highlighted ? colour::controlHover : colour::control;
            if (! isEnabled())
                bg = bg.withMultipliedAlpha (0.45f);
            g.setColour (bg);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float iconSz = std::clamp (std::min (r.getWidth(), r.getHeight()) * 0.52f, 10.0f, 20.0f);
            tabler::draw (g, icon, r.withSizeKeepingCentre (iconSz, iconSz),
                          isEnabled() ? colour::text : colour::textFaint, 1.8f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        tabler::Icon icon;
    };

    struct PluginChrome::PresetButtonV5 final : public juce::Button
    {
        PresetButtonV5() : juce::Button ("Choose preset")
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Choose preset");
        }

        void setLabel (const juce::String& t)
        {
            if (label != t)
            {
                label = t;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::min (8.0f, r.getHeight() * 0.24f);
            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            auto inner = r.reduced (std::max (6.0f, r.getHeight() * 0.22f), 2.0f);
            const float iconSz = std::clamp (r.getHeight() * 0.44f, 10.0f, 18.0f);
            tabler::draw (g, tabler::Icon::search, inner.removeFromLeft (iconSz).withSizeKeepingCentre (iconSz, iconSz), colour::text, 1.75f);
            inner.removeFromLeft (std::max (5.0f, r.getHeight() * 0.18f));

            auto chevBox = inner.removeFromRight (std::max (12.0f, r.getHeight() * 0.36f));
            juce::Path chev;
            const float cx = chevBox.getCentreX(), cy = chevBox.getCentreY();
            const float cw = std::clamp (r.getHeight() * 0.11f, 2.5f, 4.5f);
            chev.startNewSubPath (cx - cw, cy - cw * 0.5f);
            chev.lineTo (cx, cy + cw * 0.6f);
            chev.lineTo (cx + cw, cy - cw * 0.5f);
            g.setColour (colour::textDim);
            g.strokePath (chev, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            g.setColour (colour::text);
            g.setFont (font (std::clamp (r.getHeight() * 0.34f, 9.5f, 14.0f), Weight::medium));
            g.drawText (label, inner, juce::Justification::centredLeft, true);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        juce::String label { "Default" };
    };

    struct PluginChrome::CopyBankButtonV5 final : public juce::Button
    {
        CopyBankButtonV5() : juce::Button ("Copy bank")
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("Copy active A/B bank");
        }

        void setFromBankA (bool aToB)
        {
            if (fromA != aToB)
            {
                fromA = aToB;
                repaint();
            }
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::min (8.0f, r.getHeight() * 0.24f);
            g.setColour (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control);
            g.fillRoundedRectangle (r, rad);
            g.setColour (hasKeyboardFocus (false) ? colour::accent : colour::line);
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const float fontSize = std::clamp (r.getHeight() * 0.34f, 9.5f, 13.5f);
            const float third = r.getWidth() / 3.0f;
            g.setColour (colour::text);
            g.setFont (font (fontSize, Weight::semibold));
            g.drawText (fromA ? "A" : "B", r.withWidth (third), juce::Justification::centred);
            g.drawText (fromA ? "B" : "A", r.withLeft (r.getRight() - third), juce::Justification::centred);
            const float iconSz = std::clamp (r.getHeight() * 0.42f, 10.0f, 16.0f);
            tabler::draw (g, tabler::Icon::copyArrowRight, r.withSizeKeepingCentre (iconSz, iconSz), colour::text, 1.8f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        bool fromA = true;
    };

    struct PluginChrome::ControlsToggleButtonV5 final : public juce::Button
    {
        explicit ControlsToggleButtonV5 (int count)
            : juce::Button ("Controls"), paramCount (count)
        {
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTitle ("All controls drawer");
        }

        void setOpen (bool o) { if (open != o) { open = o; repaint(); } }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            const float rad = std::min (8.0f, r.getHeight() * 0.26f);
            g.setColour (open ? colour::accent : (down ? colour::controlDown : highlighted ? colour::controlHover : colour::control));
            g.fillRoundedRectangle (r, rad);
            g.setColour (open ? colour::accent : (hasKeyboardFocus (false) ? colour::accent : colour::line));
            g.drawRoundedRectangle (r, rad, hasKeyboardFocus (false) ? 1.8f : 1.0f);

            const auto fg = open ? colour::onAccent : colour::text;
            const bool tiny = r.getWidth() < 76.0f;
            auto inner = r.reduced (std::max (tiny ? 3.0f : 6.0f, r.getHeight() * 0.22f), 1.0f);
            const float iconSz = std::clamp (r.getHeight() * 0.50f, 8.0f, 16.0f);
            tabler::draw (g, tabler::Icon::sliders, inner.removeFromLeft (iconSz).withSizeKeepingCentre (iconSz, iconSz), fg, 1.75f);
            inner.removeFromLeft (tiny ? 3.0f : 5.0f);
            g.setColour (fg);
            g.setFont (font (std::clamp (r.getHeight() * (tiny ? 0.48f : 0.40f), tiny ? 7.5f : 9.5f, 13.0f), Weight::semibold));
            const juce::String label = tiny ? (juce::String (paramCount) + " params") : ("Controls - " + juce::String (paramCount));
            g.drawFittedText (label, inner.toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
        }

        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        int paramCount = 0;
        bool open = false;
    };

    // ---------------------------------------------------------------------- ControlsDrawer (all 1..N params)
    struct PluginChrome::ControlsDrawer final : public juce::Component
    {
        struct ParamRow final : public juce::Component
        {
            ParamRow (PluginChrome& c, const dsp::ParamSpec& sp)
                : chrome (c), spec (sp), toggle ("On", "Off", colour::accent)
            {
                if (dsp::choiceCount (spec) > 0)
                {
                    for (int i = 0; i < dsp::choiceCount (spec); ++i)
                        choice.addItem (juce::String::fromUTF8 (dsp::choiceName (spec, static_cast<float> (i)).c_str()), i + 1);
                    choice.setTitle (spec.name);
                    choice.onChange = [this]
                    {
                        const float next = static_cast<float> (choice.getSelectedId() - 1);
                        if (next >= 0.0f)
                        {
                            currentVal = next;
                            chrome.edit ([id = spec.id, next] (model::Effect& e) { e.params[id] = next; }, true);
                            repaint();
                        }
                    };
                    addAndMakeVisible (choice);
                }
                else if (spec.toggle)
                {
                    toggle.setTitle (spec.name);
                    toggle.setClickingTogglesState (false);
                    toggle.onClick = [this]
                    {
                        const float next = toggle.getToggleState() ? 0.0f : 1.0f;
                        currentVal = next;
                        chrome.edit ([id = spec.id, next] (model::Effect& e) { e.params[id] = next; }, true);
                        repaint();
                    };
                    addAndMakeVisible (toggle);
                }
                else
                {
                    slider.setSliderStyle (juce::Slider::LinearHorizontal);
                    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
                    slider.setRange (spec.min, spec.max, 0.0);
                    slider.setDoubleClickReturnValue (true, spec.defaultValue);
                    if (spec.logarithmic && spec.min > 0.0f)
                        slider.setSkewFactorFromMidPoint (std::sqrt (static_cast<double> (spec.min) * spec.max));
                    slider.setTitle (spec.name);
                    slider.onDragStart = [this]
                    {
                        chrome.studio.checkpoint();
                        chrome.studio.automationGesture (model::AutomationTarget::effectParam, chrome.channel(), chrome.effectId, spec.id, true);
                    };
                    slider.onDragEnd = [this]
                    {
                        chrome.studio.automationGesture (model::AutomationTarget::effectParam, chrome.channel(), chrome.effectId, spec.id, false);
                    };
                    slider.onValueChange = [this]
                    {
                        const float v = static_cast<float> (slider.getValue());
                        currentVal = v;
                        chrome.edit ([id = spec.id, v] (model::Effect& e) { e.params[id] = v; }, false);
                        repaint();
                    };
                    addAndMakeVisible (slider);
                }
            }

            void setValue (float v)
            {
                currentVal = v;
                if (dsp::choiceCount (spec) > 0)
                    choice.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification);
                else if (spec.toggle)
                    toggle.setToggleState (v >= 0.5f, juce::dontSendNotification);
                else if (! slider.isMouseButtonDown())
                    slider.setValue (v, juce::dontSendNotification);
                repaint();
            }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds();
                g.setColour (colour::hairline);
                g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);

                auto left = r.removeFromLeft (180);
                g.setColour (colour::text);
                g.setFont (font (type::label, Weight::medium));
                g.drawText (spec.name, left.reduced (6, 0), juce::Justification::centredLeft, true);

                auto right = r.removeFromRight (96);
                g.setColour (colour::accent);
                g.setFont (monoFont (type::caption));
                const juce::String valStr = spec.toggle ? (currentVal >= 0.5f ? "On" : "Off")
                                                        : PluginChrome::formatParamValue (spec, currentVal);
                g.drawText (valStr, right.reduced (6, 0), juce::Justification::centredRight, true);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                r.removeFromLeft (184);
                r.removeFromRight (100);
                if (dsp::choiceCount (spec) > 0)
                    choice.setBounds (r.reduced (4, 4));
                else if (spec.toggle)
                    toggle.setBounds (r.withSizeKeepingCentre (std::min (96, r.getWidth()), 24));
                else
                    slider.setBounds (r.reduced (4, 4));
            }

            PluginChrome& chrome;
            dsp::ParamSpec spec;
            float currentVal = 0.0f;
            juce::Slider slider;
            PillSwitch toggle;
            juce::ComboBox choice;
        };

        struct RowContainer final : public juce::Component
        {
            static constexpr int rowH = 34;
            juce::OwnedArray<ParamRow> rows;

            void layoutRows (int width)
            {
                const int w = std::max (240, width);
                int y = 0;
                for (auto* r : rows)
                {
                    r->setBounds (0, y, w, rowH);
                    y += rowH;
                }
                setSize (w, std::max (rowH, y));
            }
        };

        explicit ControlsDrawer (PluginChrome& c)
            : chrome (c), container (std::make_unique<RowContainer>())
        {
            setWantsKeyboardFocus (true);
            setTitle ("All effect controls");

            closeBtn.setTooltip ("Close controls drawer (Esc)");
            closeBtn.onClick = [this] { chrome.setControlsDrawerOpen (false); };
            addAndMakeVisible (closeBtn);

            for (const auto& sp : dsp::paramSpecs (chrome.fxType))
            {
                auto* row = container->rows.add (new ParamRow (chrome, sp));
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
            {
                const auto it = e->params.find (r->spec.id);
                r->setValue (it != e->params.end() ? it->second : r->spec.defaultValue);
            }
        }

        void syncAutomated()
        {
            const int ch = chrome.channel();
            if (ch < 0)
                return;
            for (auto* r : container->rows)
                if (const auto v = chrome.studio.automatedValue (model::AutomationTarget::effectParam, ch, chrome.effectId, r->spec.id))
                    r->setValue (*v);
        }

        [[nodiscard]] int rowCount() const noexcept { return container->rows.size(); }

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
            g.drawText (juce::String (dsp::displayName (chrome.fxType)) + " - All Controls (" + juce::String (rowCount()) + ")",
                        hdr.withTrimmedRight (80), juce::Justification::centredLeft, true);

            g.setColour (colour::hairline);
            g.fillRect (12, 44, getWidth() - 24, 1);
        }

        void resized() override
        {
            auto hdr = getLocalBounds().reduced (14, 10).removeFromTop (28);
            closeBtn.setBounds (hdr.removeFromRight (68));
            auto body = getLocalBounds().reduced (12, 10).withTrimmedTop (40);
            viewport.setBounds (body);
            container->layoutRows (std::max (240, body.getWidth() - viewport.getScrollBarThickness() - 2));
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::escapeKey)
            {
                chrome.setControlsDrawerOpen (false);
                return true;
            }
            return false;
        }

        PluginChrome& chrome;
        juce::TextButton closeBtn { "Close" };
        juce::Viewport viewport;
        std::unique_ptr<RowContainer> container;
    };

    // ---------------------------------------------------------------------- ResizeGripV5
    struct PluginChrome::ResizeGripV5 final : public juce::Component, public juce::SettableTooltipClient
    {
        explicit ResizeGripV5 (PluginChrome& c) : chrome (c)
        {
            setWantsKeyboardFocus (true);
            setTitle ("Resize editor (50% to 200%)");
            setTooltip ("Drag to resize (50% - 200%). Double-click or press Enter to reset to 100%. Right-click for zoom menu.");
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        }

        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (2.0f);
            tabler::draw (g, tabler::Icon::resizeCorner, r,
                          hovering || dragging || hasKeyboardFocus (false) ? colour::accent : colour::textDim, 1.8f);
            if (hasKeyboardFocus (false))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 3.0f, 1.4f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { hovering = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hovering = false; repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
            {
                chrome.showZoomMenu (e.getScreenPosition());
                return;
            }
            dragging = true;
            startScale = chrome.currentScale();
            startScreen = e.getScreenPosition();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging || chrome.baseWidth <= 0)
                return;
            const auto delta = e.getScreenPosition() - startScreen;
            const float dx = static_cast<float> (delta.x) / static_cast<float> (chrome.baseWidth);
            const float dy = static_cast<float> (delta.y) / static_cast<float> (std::max (1, chrome.baseHeight));
            const float next = PluginChrome::clampScale (startScale + (std::abs (dx) >= std::abs (dy) ? dx : dy));
            if (chrome.onScaleRequested)
                chrome.onScaleRequested (next);
        }

        void mouseUp (const juce::MouseEvent&) override { dragging = false; repaint(); }

        void mouseDoubleClick (const juce::MouseEvent&) override
        {
            if (chrome.onScaleRequested)
                chrome.onScaleRequested (PluginChrome::defaultScale);
        }

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                if (chrome.onScaleRequested)
                    chrome.onScaleRequested (PluginChrome::defaultScale);
                return true;
            }
            return false;
        }

        PluginChrome& chrome;
        bool hovering = false, dragging = false;
        float startScale = 1.0f;
        juce::Point<int> startScreen;
    };

    // ---------------------------------------------------------------------- PluginChrome core
    PluginChrome::PluginChrome (juce::Component& h, Studio& s, model::Id id, dsp::EffectType t, int baseW, int baseH)
        : host (h), studio (s), effectId (id), fxType (t), baseWidth (baseW), baseHeight (baseH)
    {
        const auto& specs = dsp::paramSpecs (fxType);
        for (const auto& sp : specs)
            loadedPresetBaseline[sp.id] = sp.defaultValue;

        prevPresetBtn = std::make_unique<IconButtonV5> ("Previous preset", tabler::Icon::chevronLeft);
        prevPresetBtn->setTooltip ("Previous preset");
        prevPresetBtn->onClick = [this] { stepPreset (-1); };

        presetSelectorBtn = std::make_unique<PresetButtonV5>();
        presetSelectorBtn->setTooltip (EffectPresetView::hasBuiltInPresets (fxType)
                                           ? "Search and browse presets across all banks, or save your own"
                                           : "Your saved presets for this effect, and Save as preset");
        presetSelectorBtn->onClick = [this]
        {
            if (onPresetSelectorClicked)
                onPresetSelectorClicked();
            else
                EffectPresetView::open (studio, effectId, *presetSelectorBtn);
        };

        nextPresetBtn = std::make_unique<IconButtonV5> ("Next preset", tabler::Icon::chevronRight);
        nextPresetBtn->setTooltip ("Next preset");
        nextPresetBtn->onClick = [this] { stepPreset (1); };

        restorePresetBtn = std::make_unique<IconButtonV5> ("Restore active bank to preset", tabler::Icon::restore);
        restorePresetBtn->setTooltip ("Restore active bank only to current preset (preserves the other A/B bank and outer bypass; Undo supported)");
        restorePresetBtn->onClick = [this] { restoreActiveBankToPreset(); };

        abSelector.setAccentSelected (true);
        abSelector.setSelected (0, false);
        abSelector.setTitle ("A/B comparison bank selector");
        abSelector.onChange = [this] (int idx) { selectBank (idx); };

        copyAbBtn = std::make_unique<CopyBankButtonV5>();
        copyAbBtn->setTooltip ("Copy Bank A into Bank B");
        copyAbBtn->onClick = [this] { copyActiveBankToOther(); };

        activeSwitch.setFramedRightThumb (true);
        activeSwitch.setClickingTogglesState (false);
        activeSwitch.setTitle ("Plug-in processing Active / Bypass");
        activeSwitch.setTooltip ("Host processing Active / Bypass (independent of module power)");
        activeSwitch.onClick = [this]
        {
            edit ([] (model::Effect& e) { e.bypassed = ! e.bypassed; }, true);
            if (onChromeStateChanged) onChromeStateChanged();
            if (onBypassToggled) onBypassToggled();
        };

        controlsBtn = std::make_unique<ControlsToggleButtonV5> (static_cast<int> (specs.size()));
        controlsBtn->setTooltip ("Open scrollable drawer with all " + juce::String (static_cast<int> (specs.size())) + " parameters");
        controlsBtn->onClick = [this] { toggleControlsDrawer(); };

        if (dsp::supportsSidechain (fxType))
        {
            keyBox.setTooltip ("Sidechain: the channel whose level drives this effect");
            keyBox.setTitle ("Sidechain key");
            keyBox.onChange = [this]
            {
                const int key = keyBox.getSelectedId() - 1;
                edit ([key] (model::Effect& e) { e.sidechain = key > 0 ? key : -1; }, true);
            };
        }

        zoomBtn.setTitle ("Editor zoom");
        zoomBtn.setTooltip ("Editor zoom (50% - 200%). Click for zoom menu.");
        zoomBtn.onClick = [this]
        {
            if (onZoomButtonClicked)
                onZoomButtonClicked();
            else
                showZoomMenu (zoomBtn.getScreenBounds().getBottomLeft());
        };

        resizeGrip = std::make_unique<ResizeGripV5> (*this);
        controlsDrawer = std::make_unique<ControlsDrawer> (*this);
        controlsDrawer->setVisible (false);

        reloadPresetList();
        syncBankUi();
    }

    PluginChrome::~PluginChrome() = default;

    void PluginChrome::attachToHost()
    {
        host.addAndMakeVisible (*prevPresetBtn);
        host.addAndMakeVisible (*presetSelectorBtn);
        host.addAndMakeVisible (*nextPresetBtn);
        host.addAndMakeVisible (*restorePresetBtn);
        host.addAndMakeVisible (abSelector);
        host.addAndMakeVisible (*copyAbBtn);
        host.addAndMakeVisible (activeSwitch);

        host.addAndMakeVisible (*controlsBtn);
        if (dsp::supportsSidechain (fxType))
            host.addAndMakeVisible (keyBox);
        host.addAndMakeVisible (zoomBtn);
        host.addAndMakeVisible (*resizeGrip);
        host.addChildComponent (*controlsDrawer);
    }

    model::Effect* PluginChrome::effect() const { return studio.project().findEffect (effectId); }

    int PluginChrome::channel() const
    {
        int ch = -1;
        (void) studio.project().findEffect (effectId, &ch);
        return ch;
    }

    juce::String PluginChrome::channelLabel() const
    {
        const int ch = channel();
        if (ch <= 0)
            return "Master";
        const auto& mixer = studio.project().mixer;
        if (ch < static_cast<int> (mixer.size()))
            return "Ch " + juce::String (ch) + " " + juce::String::fromUTF8 (mixer[static_cast<size_t> (ch)].name.c_str());
        return "Ch " + juce::String (ch);
    }

    void PluginChrome::edit (const std::function<void (model::Effect&)>& fn, bool checkpoint)
    {
        if (effect() == nullptr)
            return;
        if (checkpoint)
            studio.checkpoint();
        if (auto* e = effect())
            fn (*e);
        studio.changed();
    }

    void PluginChrome::reloadPresetList()
    {
        presetList.clear();
        const auto& specs = dsp::paramSpecs (fxType);
        for (const auto& bp : dsp::builtInPresets (fxType))
        {
            PresetEntry pe;
            pe.name = juce::String::fromUTF8 (bp.name.c_str());
            const auto vals = dsp::valuesFor (fxType, bp);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                pe.params[specs[i].id] = vals[i];
            presetList.push_back (std::move (pe));
        }
        for (const auto& up : effectPresets::listFor (studio.userLibraryFolder(), fxType))
        {
            PresetEntry pe;
            pe.name = up.name;
            pe.isUser = true;
            pe.userFile = up.file;
            const auto vals = effectPresets::valuesFor (up);
            for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
                pe.params[specs[i].id] = vals[i];
            presetList.push_back (std::move (pe));
        }
        prevPresetBtn->setEnabled (! presetList.empty());
        nextPresetBtn->setEnabled (! presetList.empty());
    }

    void PluginChrome::reloadPresets()
    {
        reloadPresetList();
        currentPresetIndex = -1;
        currentPresetIsUser = false;
        updatePresetLabel();
    }

    void PluginChrome::recallPreset (const juce::String& name, const std::map<std::string, float>& params, bool isUserPreset)
    {
        std::map<std::string, float> target = params;
        if (mixLockEnabled)
        {
            if (const auto* e = effect())
                if (const auto it = e->params.find ("mix"); it != e->params.end())
                    target["mix"] = it->second;
        }
        loadedPresetBaseline = params;
        loadedPresetName = name;
        currentPresetIsUser = isUserPreset;
        bankBaseline[activeBank] = params;
        bankPresetName[activeBank] = name;
        bankPresetIsUser[activeBank] = isUserPreset;
        bankParams[activeBank] = target;
        bankInitialised[activeBank] = true;
        edit ([&target] (model::Effect& e)
        {
            for (const auto& [k, v] : target)
                e.params[k] = v;
        }, true);
        updatePresetLabel();
        if (onChromeStateChanged) onChromeStateChanged();
    }

    void PluginChrome::initActiveBankToDefault()
    {
        const auto& specs = dsp::paramSpecs (fxType);
        std::map<std::string, float> defs;
        for (const auto& sp : specs)
            defs[sp.id] = sp.defaultValue;
        recallPreset ("Default", defs, false);
    }

    void PluginChrome::seedBankSnapshot (int bankIndex, const juce::String& name, const std::map<std::string, float>& params)
    {
        const int idx = juce::jlimit (0, 1, bankIndex);
        bankParams[idx] = params;
        bankBaseline[idx] = params;
        bankPresetName[idx] = name;
        bankPresetIsUser[idx] = false;
        bankInitialised[idx] = true;
    }

    void PluginChrome::stepPreset (int delta)
    {
        reloadPresetList();
        if (presetList.empty())
            return;
        const int n = static_cast<int> (presetList.size());
        currentPresetIndex = currentPresetIndex < 0 ? (delta >= 0 ? 0 : n - 1)
                                                    : ((currentPresetIndex + delta) % n + n) % n;
        const auto& chosen = presetList[static_cast<size_t> (currentPresetIndex)];
        recallPreset (chosen.name, chosen.params, chosen.isUser);
    }

    void PluginChrome::selectBank (int bankIndex)
    {
        bankIndex = juce::jlimit (0, 1, bankIndex);
        if (bankIndex == activeBank)
            return;
        if (const auto* e = effect())
        {
            bankParams[activeBank] = e->params;
            bankBaseline[activeBank] = loadedPresetBaseline;
            bankPresetName[activeBank] = loadedPresetName;
            bankPresetIsUser[activeBank] = currentPresetIsUser;
            bankInitialised[activeBank] = true;
            activeBank = bankIndex;
            if (! bankInitialised[activeBank])
            {
                bankParams[activeBank] = e->params;
                bankBaseline[activeBank] = loadedPresetBaseline;
                bankPresetName[activeBank] = loadedPresetName;
                bankPresetIsUser[activeBank] = currentPresetIsUser;
                bankInitialised[activeBank] = true;
            }
            else
            {
                loadedPresetBaseline = bankBaseline[activeBank].empty() ? loadedPresetBaseline : bankBaseline[activeBank];
                loadedPresetName = bankPresetName[activeBank];
                currentPresetIsUser = bankPresetIsUser[activeBank];
                const auto target = bankParams[activeBank];
                edit ([&target] (model::Effect& fx) { fx.params = target; }, true);
            }
            syncBankUi();
            updatePresetLabel();
            if (onChromeStateChanged) onChromeStateChanged();
        }
    }

    void PluginChrome::copyActiveBankToOther()
    {
        const int other = 1 - activeBank;
        if (const auto* e = effect())
        {
            bankParams[activeBank] = e->params;
            bankBaseline[activeBank] = loadedPresetBaseline;
            bankPresetName[activeBank] = loadedPresetName;
            bankPresetIsUser[activeBank] = currentPresetIsUser;
            bankInitialised[activeBank] = true;
            bankParams[other] = e->params;
            bankBaseline[other] = loadedPresetBaseline;
            bankPresetName[other] = loadedPresetName;
            bankPresetIsUser[other] = currentPresetIsUser;
            bankInitialised[other] = true;
            syncBankUi();
        }
    }

    void PluginChrome::restoreActiveBankToPreset()
    {
        auto target = loadedPresetBaseline;
        if (mixLockEnabled)
        {
            if (const auto* e = effect())
                if (const auto it = e->params.find ("mix"); it != e->params.end())
                    target["mix"] = it->second;
        }
        bankParams[activeBank] = target;
        bankInitialised[activeBank] = true;
        edit ([&target] (model::Effect& e)
        {
            for (const auto& [k, v] : target)
                e.params[k] = v;
        }, true);
        updatePresetLabel();
        if (onChromeStateChanged) onChromeStateChanged();
    }

    void PluginChrome::initToDefaults()
    {
        const auto& specs = dsp::paramSpecs (fxType);
        std::map<std::string, float> defs;
        for (const auto& sp : specs)
            defs[sp.id] = sp.defaultValue;
        loadedPresetBaseline = defs;
        loadedPresetName = "Default";
        currentPresetIsUser = false;
        currentPresetIndex = -1;
        bankParams[activeBank] = defs;
        bankInitialised[activeBank] = true;
        edit ([&defs] (model::Effect& e)
        {
            for (const auto& [k, v] : defs)
                e.params[k] = v;
        }, true);
        updatePresetLabel();
        if (onChromeStateChanged) onChromeStateChanged();
    }

    void PluginChrome::reloadPresetsAndRefresh()
    {
        reloadPresetList();
        updatePresetLabel();
    }

    void PluginChrome::setLoadedPresetOverride (const juce::String& name, const std::map<std::string, float>& baseline)
    {
        currentPresetIndex = -1;
        loadedPresetName = name;
        loadedPresetBaseline = baseline;
        currentPresetIsUser = false;
        bankParams[activeBank] = baseline;
        bankInitialised[activeBank] = true;
        updatePresetLabel();
    }

    bool PluginChrome::isCurrentPresetUser() const noexcept
    {
        if (currentPresetIsUser)
            return true;
        return currentPresetIndex >= 0
            && currentPresetIndex < static_cast<int> (presetList.size())
            && presetList[static_cast<size_t> (currentPresetIndex)].isUser;
    }

    juce::File PluginChrome::currentUserPresetFile() const
    {
        if (currentPresetIndex >= 0
            && currentPresetIndex < static_cast<int> (presetList.size())
            && presetList[static_cast<size_t> (currentPresetIndex)].isUser)
            return presetList[static_cast<size_t> (currentPresetIndex)].userFile;
        return activeUserPresetFile();
    }

    bool PluginChrome::hasBankChanged() const
    {
        const auto* e = effect();
        if (e == nullptr)
            return false;
        return ! paramsMatchMap (dsp::paramSpecs (fxType), e->params, loadedPresetBaseline);
    }

    juce::File PluginChrome::activeUserPresetFile() const
    {
        const auto* e = effect();
        if (e == nullptr)
            return {};
        const auto& specs = dsp::paramSpecs (fxType);
        for (const auto& pe : presetList)
            if (pe.userFile.existsAsFile() && paramsMatchMap (specs, e->params, pe.params))
                return pe.userFile;
        return {};
    }

    juce::String PluginChrome::activeUserPresetName() const
    {
        const auto* e = effect();
        if (e == nullptr)
            return {};
        const auto& specs = dsp::paramSpecs (fxType);
        for (const auto& pe : presetList)
            if (pe.userFile.existsAsFile() && paramsMatchMap (specs, e->params, pe.params))
                return pe.name;
        return {};
    }

    void PluginChrome::syncBankUi()
    {
        abSelector.setSelected (activeBank, false);
        copyAbBtn->setFromBankA (activeBank == 0);
        copyAbBtn->setTooltip (activeBank == 0 ? "Copy Bank A into Bank B" : "Copy Bank B into Bank A");
        restorePresetBtn->setTooltip (activeBank == 0
                                          ? "Restore current preset in Bank A (preserves Bank B and outer bypass; Undo supported)"
                                          : "Restore current preset in Bank B (preserves Bank A and outer bypass; Undo supported)");
    }

    void PluginChrome::updatePresetLabel()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        const auto& specs = dsp::paramSpecs (fxType);
        // Check if current params match a known preset
        for (size_t i = 0; i < presetList.size(); ++i)
        {
            if (paramsMatchMap (specs, e->params, presetList[i].params))
            {
                currentPresetIndex = static_cast<int> (i);
                loadedPresetName = presetList[i].name;
                loadedPresetBaseline = presetList[i].params;
                currentPresetIsUser = presetList[i].isUser;
                presetSelectorBtn->setLabel (loadedPresetName);
                return;
            }
        }
        if (paramsMatchMap (specs, e->params, loadedPresetBaseline))
            presetSelectorBtn->setLabel (loadedPresetName);
        else
            presetSelectorBtn->setLabel ((loadedPresetName == "Default" ? juce::String ("Custom") : loadedPresetName) + " *");
    }

    juce::String PluginChrome::currentPresetLabel() const
    {
        return presetSelectorBtn != nullptr ? presetSelectorBtn->label : juce::String ("Default");
    }

    bool PluginChrome::isActiveOn() const noexcept
    {
        return activeSwitch.getToggleState();
    }

    void PluginChrome::setControlsDrawerOpen (bool open)
    {
        if (controlsDrawer == nullptr)
            return;
        controlsDrawer->setVisible (open);
        controlsBtn->setOpen (open);
        if (open)
        {
            controlsDrawer->refreshFromEffect (effect());
            controlsDrawer->toFront (true);
            controlsDrawer->grabKeyboardFocus();
        }
        host.repaint();
    }

    void PluginChrome::toggleControlsDrawer()
    {
        setControlsDrawerOpen (! isControlsDrawerOpen());
    }

    bool PluginChrome::isControlsDrawerOpen() const noexcept
    {
        return controlsDrawer != nullptr && controlsDrawer->isVisible();
    }

    int PluginChrome::controlsDrawerParamCount() const noexcept
    {
        return controlsDrawer != nullptr ? controlsDrawer->rowCount() : 0;
    }

    void PluginChrome::refreshFromModel()
    {
        const auto* e = effect();
        if (e == nullptr)
            return;
        activeSwitch.setToggleState (! e->bypassed, juce::dontSendNotification);
        bankParams[activeBank] = e->params;
        bankInitialised[activeBank] = true;
        updatePresetLabel();

        if (dsp::supportsSidechain (fxType))
        {
            keyBox.clear (juce::dontSendNotification);
            keyBox.addItem ("Key: itself", 1);
            const auto& mixer = studio.project().mixer;
            const int ch = channel();
            for (int c = 1; c < static_cast<int> (mixer.size()); ++c)
            {
                if (c == ch)
                    continue;
                auto test = studio.project();
                if (auto* t = test.findEffect (effectId))
                    t->sidechain = -1;
                keyBox.addItem ("Key: " + juce::String (c) + " " + juce::String::fromUTF8 (mixer[static_cast<size_t> (c)].name.c_str()), c + 1);
                keyBox.setItemEnabled (c + 1, ch > 0 && test.canRoute (c, ch));
            }
            keyBox.setSelectedId (e->sidechain > 0 ? e->sidechain + 1 : 1, juce::dontSendNotification);
        }

        if (controlsDrawer != nullptr)
            controlsDrawer->refreshFromEffect (e);
    }

    void PluginChrome::syncAutomatedValues()
    {
        if (controlsDrawer != nullptr && controlsDrawer->isVisible())
            controlsDrawer->syncAutomated();
    }

    void PluginChrome::showZoomMenu (juce::Point<int> screenPos)
    {
        juce::PopupMenu menu;
        const float cur = currentScale();
        for (const float pct : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int pctInt = juce::roundToInt (pct * 100.0f);
            menu.addItem (juce::String (pctInt) + "%", true, std::abs (cur - pct) < 0.03f,
                          [this, pct] { if (onScaleRequested) onScaleRequested (pct); });
        }
        menu.addSeparator();
        menu.addItem ("Reset to 100%", true, false,
                      [this] { if (onScaleRequested) onScaleRequested (defaultScale); });
        if (onSaveDefaultScale)
            menu.addItem ("Save current size as default", true, false,
                          [this, cur] { onSaveDefaultScale (cur); });
        if (onResetDefaultScale)
            menu.addItem ("Reset saved default size", true, false,
                          [this] { onResetDefaultScale(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 }));
    }

    // ---------------------------------------------------------------------- layout & geometry
    juce::Rectangle<int> PluginChrome::contentArea (juce::Rectangle<int> bounds, float scale) const noexcept
    {
        if (mrEqLayout)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
            return { bounds.getX() + juce::roundToInt (12.0f * sx),
                     bounds.getY() + juce::roundToInt (74.0f * sy),
                     std::max (40, juce::roundToInt (936.0f * sx)),
                     std::max (40, juce::roundToInt (516.0f * sy)) };
        }
        if (compact588Layout)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (std::max (1, baseWidth));
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (std::max (1, baseHeight));
            const int padX = std::max (6, juce::roundToInt (12.0f * sx));
            const int topH = std::max (28, juce::roundToInt (58.0f * sy));
            const int botH = std::max (20, juce::roundToInt (40.0f * sy));
            return { bounds.getX() + padX,
                     bounds.getY() + topH + std::max (1, juce::roundToInt (2.0f * sy)),
                     std::max (40, bounds.getWidth() - 2 * padX),
                     std::max (40, bounds.getHeight() - topH - botH - std::max (2, juce::roundToInt (4.0f * sy))) };
        }
        const int padX = std::max (6, juce::roundToInt (12.0f * scale));
        const int topH = std::max (40, juce::roundToInt (static_cast<float> (headerHeight) * scale));
        const int botH = std::max (26, juce::roundToInt (static_cast<float> (footerHeight) * scale));
        return { bounds.getX() + padX,
                 bounds.getY() + topH + std::max (1, juce::roundToInt (scale)),
                 std::max (40, bounds.getWidth() - 2 * padX),
                 std::max (40, bounds.getHeight() - topH - botH - std::max (4, juce::roundToInt (8.0f * scale))) };
    }

    PluginChrome::BodyFrame PluginChrome::computeBodyFrame (juce::Rectangle<int> bounds, float scale,
                                                            int legacyBodyW, int legacyTotalH, int legacyHeaderH) const noexcept
    {
        BodyFrame bf;
        bf.content = contentArea (bounds, scale);
        const int innerPad = std::max (4, juce::roundToInt (6.0f * scale));
        const auto inner = bf.content.reduced (innerPad);
        const int bodyH = std::max (40, legacyTotalH - legacyHeaderH);
        bf.scale = std::min (static_cast<float> (inner.getWidth()) / static_cast<float> (std::max (1, legacyBodyW)),
                             static_cast<float> (inner.getHeight()) / static_cast<float> (bodyH));
        bf.ox = static_cast<float> (inner.getX()) + (static_cast<float> (inner.getWidth()) - static_cast<float> (legacyBodyW) * bf.scale) * 0.5f;
        bf.oy = static_cast<float> (inner.getY()) + (static_cast<float> (inner.getHeight()) - static_cast<float> (bodyH) * bf.scale) * 0.5f
              - static_cast<float> (legacyHeaderH) * bf.scale;
        return bf;
    }

    juce::Rectangle<int> PluginChrome::upperDeckArea (juce::Rectangle<int> bounds, float scale) const noexcept
    {
        const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (standardWidth);
        const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (standardHeight);
        juce::ignoreUnused (scale);
        return { bounds.getX() + juce::roundToInt (12.0f * sx),
                 bounds.getY() + juce::roundToInt (79.0f * sy),
                 std::max (40, juce::roundToInt (936.0f * sx)),
                 std::max (40, juce::roundToInt (222.0f * sy)) };
    }

    juce::Rectangle<int> PluginChrome::lowerDeckArea (juce::Rectangle<int> bounds, float scale) const noexcept
    {
        const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (standardWidth);
        const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (standardHeight);
        juce::ignoreUnused (scale);
        return { bounds.getX() + juce::roundToInt (12.0f * sx),
                 bounds.getY() + juce::roundToInt (311.0f * sy),
                 std::max (40, juce::roundToInt (936.0f * sx)),
                 std::max (40, juce::roundToInt (132.0f * sy)) };
    }

    void PluginChrome::layout (juce::Rectangle<int> bounds, float scale)
    {
        uiScale = clampScale (scale);
        zoomBtn.setButtonText (juce::String (juce::roundToInt (uiScale * 100.0f)) + "%");

        if (mrEqLayout)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
            auto rx = [&] (float x, float y, float w, float h) -> juce::Rectangle<int>
            {
                return { bounds.getX() + juce::roundToInt (x * sx),
                         bounds.getY() + juce::roundToInt (y * sy),
                         std::max (14, juce::roundToInt (w * sx)),
                         std::max (16, juce::roundToInt (h * sy)) };
            };

            prevPresetBtn->setBounds     (rx (262.0f, 16.0f,  38.0f, 38.0f));
            presetSelectorBtn->setBounds (rx (300.0f, 16.0f, 246.0f, 38.0f));
            nextPresetBtn->setBounds     (rx (546.0f, 16.0f,  38.0f, 38.0f));
            restorePresetBtn->setBounds  (rx (592.0f, 16.0f,  38.0f, 38.0f));
            abSelector.setBounds         (rx (652.0f, 16.0f,  79.0f, 38.0f));
            copyAbBtn->setBounds         (rx (738.0f, 16.0f,  72.0f, 38.0f));
            activeSwitch.setBounds       (rx (824.0f, 19.0f, 122.0f, 32.0f));

            controlsBtn->setBounds       (rx ( 13.0f, 602.0f, 112.0f, 30.0f));
            zoomBtn.setBounds            (rx (802.0f, 602.0f,  94.0f, 30.0f));
            resizeGrip->setBounds        (rx (916.0f, 603.0f,  30.0f, 28.0f));

            if (controlsDrawer != nullptr)
            {
                auto drawerRect = contentArea (bounds, uiScale).reduced (std::max (8, juce::roundToInt (16.0f * sx)),
                                                                         std::max (6, juce::roundToInt (10.0f * sy)));
                controlsDrawer->setBounds (drawerRect);
            }
            return;
        }

        if (compact588Layout)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (std::max (1, baseWidth));
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (std::max (1, baseHeight));
            auto rx = [&] (float x, float y, float w, float h) -> juce::Rectangle<int>
            {
                return { bounds.getX() + juce::roundToInt (x * sx),
                         bounds.getY() + juce::roundToInt (y * sy),
                         std::max (14, juce::roundToInt (w * sx)),
                         std::max (14, juce::roundToInt (h * sy)) };
            };

            // 960x588 v5.1 single-row compact header (y=0..58)
            prevPresetBtn->setBounds     (rx (241.0f, 11.0f,  38.0f, 37.0f));
            presetSelectorBtn->setBounds (rx (279.0f, 11.0f, 240.0f, 37.0f));
            nextPresetBtn->setBounds     (rx (519.0f, 11.0f,  38.0f, 37.0f));
            restorePresetBtn->setBounds  (rx (565.0f, 11.0f,  38.0f, 37.0f));
            abSelector.setBounds         (rx (626.0f, 11.0f,  80.0f, 37.0f));
            copyAbBtn->setBounds         (rx (714.0f, 11.0f,  73.0f, 37.0f));
            activeSwitch.setBounds       (rx (810.0f, 12.0f, 136.0f, 35.0f));

            // 960x588 v5.1 footer (y=548..588)
            controlsBtn->setBounds (rx (12.0f,  553.0f, 118.0f, 26.0f));
            zoomBtn.setBounds      (rx (814.0f, 553.0f,  94.0f, 26.0f));
            resizeGrip->setBounds  (rx (918.0f, 554.0f,  28.0f, 28.0f));

            if (controlsDrawer != nullptr)
            {
                auto drawerRect = contentArea (bounds, uiScale).reduced (std::max (8, juce::roundToInt (16.0f * sx)),
                                                                         std::max (6, juce::roundToInt (10.0f * sy)));
                controlsDrawer->setBounds (drawerRect);
            }
            return;
        }

        if (compact960x654Mode)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
            auto rx = [&] (float x, float y, float w, float h) -> juce::Rectangle<int>
            {
                return { bounds.getX() + juce::roundToInt (x * sx),
                         bounds.getY() + juce::roundToInt (y * sy),
                         std::max (14, juce::roundToInt (w * sx)),
                         std::max (14, juce::roundToInt (h * sy)) };
            };

            // Exact Mr Reverb v5.1 960x654 compact 58px header
            prevPresetBtn->setBounds     (rx (241.0f, 11.0f,  38.0f, 37.0f));
            presetSelectorBtn->setBounds (rx (279.0f, 11.0f, 240.0f, 37.0f));
            nextPresetBtn->setBounds     (rx (519.0f, 11.0f,  38.0f, 37.0f));
            restorePresetBtn->setBounds  (rx (565.0f, 11.0f,  38.0f, 37.0f));
            abSelector.setBounds         (rx (626.0f, 11.0f,  80.0f, 37.0f));
            copyAbBtn->setBounds         (rx (714.0f, 11.0f,  73.0f, 37.0f));
            activeSwitch.setBounds       (rx (812.0f, 12.0f, 134.0f, 35.0f));

            // Compact 37px footer (y=617..654): Controls (left), Zoom & Resize grip (right)
            controlsBtn->setBounds (rx (12.0f, 622.0f, 118.0f, 26.0f));
            zoomBtn.setBounds      (rx (810.0f, 622.0f, 96.0f, 26.0f));
            resizeGrip->setBounds  (rx (916.0f, 622.0f, 30.0f, 26.0f));

            if (controlsDrawer != nullptr)
            {
                const auto drawerRect = rx (24.0f, 70.0f, 912.0f, 536.0f);
                controlsDrawer->setBounds (drawerRect);
            }
            return;
        }

        const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (standardWidth);
        const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (standardHeight);
        auto rx = [&] (float x, float y, float w, float h) -> juce::Rectangle<int>
        {
            return { bounds.getX() + juce::roundToInt (x * sx),
                     bounds.getY() + juce::roundToInt (y * sy),
                     std::max (14, juce::roundToInt (w * sx)),
                     std::max (16, juce::roundToInt (h * sy)) };
        };

        // Exact v5 single-row header coordinates (960x508 design grid)
        prevPresetBtn->setBounds     (rx (267.0f, 20.0f,  34.0f, 40.0f));
        presetSelectorBtn->setBounds (rx (305.0f, 20.0f, 284.0f, 40.0f));
        nextPresetBtn->setBounds     (rx (593.0f, 20.0f,  34.0f, 40.0f));
        restorePresetBtn->setBounds  (rx (633.0f, 20.0f,  37.0f, 40.0f));
        abSelector.setBounds         (rx (681.0f, 20.0f,  70.0f, 40.0f));
        copyAbBtn->setBounds         (rx (755.0f, 20.0f,  67.0f, 40.0f));
        activeSwitch.setBounds       (rx (833.0f, 22.0f, 109.0f, 36.0f));

        // Unified footer bar (y = 452..496 on 960x508)
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (footerHeight) * sy));
        auto foot = juce::Rectangle<int> (bounds.getX() + std::max (8, juce::roundToInt (12.0f * sx)),
                                          bounds.getBottom() - footH - std::max (2, juce::roundToInt (6.0f * sy)),
                                          std::max (80, bounds.getWidth() - std::max (16, juce::roundToInt (24.0f * sx))),
                                          footH);
        const int btnH = std::clamp (juce::roundToInt (30.0f * sy), 20, 34);
        const int btnY = foot.getCentreY() - btnH / 2;

        const int controlsW = std::clamp (juce::roundToInt (136.0f * sx), 88, 170);
        controlsBtn->setBounds (foot.getX(), btnY, controlsW, btnH);

        const int gripSz = std::clamp (juce::roundToInt (20.0f * sy), 14, 24);
        resizeGrip->setBounds (bounds.getRight() - gripSz - 4, bounds.getBottom() - gripSz - 4, gripSz, gripSz);

        const int zoomW = std::clamp (juce::roundToInt (56.0f * sx), 42, 72);
        zoomBtn.setBounds (foot.getRight() - gripSz - zoomW - 8, btnY, zoomW, btnH);

        if (dsp::supportsSidechain (fxType))
        {
            const int keyW = std::clamp (juce::roundToInt (136.0f * sx), 86, 172);
            const int famReserve = std::clamp (juce::roundToInt (82.0f * sx), 56, 110);
            keyBox.setBounds (zoomBtn.getX() - famReserve - keyW - 8, btnY, keyW, btnH);
        }

        if (controlsDrawer != nullptr)
        {
            auto drawerRect = contentArea (bounds, uiScale).reduced (std::max (8, juce::roundToInt (18.0f * sx)),
                                                                     std::max (6, juce::roundToInt (10.0f * sy)));
            controlsDrawer->setBounds (drawerRect);
        }
    }

    // ---------------------------------------------------------------------- painting
    void PluginChrome::paintChassis (juce::Graphics& g, juce::Rectangle<int> bounds, float scale)
    {
        const auto r = bounds.toFloat();
        const float rad = std::clamp (19.0f * scale, 8.0f, 24.0f);
        g.setColour (colour::canvas);
        g.fillRect (bounds);
        g.setColour (colour::panel);
        g.fillRoundedRectangle (r.reduced (0.5f), rad);
        g.setColour (colour::line);
        g.drawRoundedRectangle (r.reduced (0.5f), rad, 1.0f);
    }

    void PluginChrome::paintDeckCard (juce::Graphics& g, juce::Rectangle<float> rect, float scale)
    {
        const float rad = std::clamp (12.0f * scale, 6.0f, 18.0f);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (rect, rad);
        g.setColour (colour::hairline);
        g.drawRoundedRectangle (rect.reduced (0.5f), rad, 1.0f);
    }

    void PluginChrome::paintKnobReadout (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& text, float scale)
    {
        const float fSize = std::clamp (13.0f * scale, 9.0f, 16.0f);
        const auto f = monoFont (fSize);
        const float measured = juce::GlyphArrangement::getStringWidth (f, text) + std::max (14.0f, 18.0f * scale);
        const float minW = 60.0f * scale;
        const float maxW = std::min (static_cast<float> (area.getWidth()) - 4.0f, 84.0f * scale);
        const float pillW = std::clamp (measured, std::min (minW, maxW), std::max (minW, maxW));
        const float pillH = std::clamp (21.0f * scale, 15.0f, 26.0f);
        const float rad = std::clamp (5.0f * scale, 3.0f, 7.0f);

        const auto pill = area.toFloat().withSizeKeepingCentre (pillW, pillH);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (pill, rad);
        g.setColour (colour::line);
        g.drawRoundedRectangle (pill.reduced (0.5f), rad, 1.0f);
        g.setColour (colour::accent);
        g.setFont (f);
        g.drawText (text, pill.reduced (3.0f, 0.0f), juce::Justification::centred, true);
    }

    void PluginChrome::paint (juce::Graphics& g, juce::Rectangle<int> bounds, float scale, bool drawOuterChassis) const
    {
        if (compact588Layout)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (std::max (1, baseWidth));
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (std::max (1, baseHeight));
            const float s = std::min (sx, sy);
            const auto hair = colour::raised.interpolatedWith (colour::text, 0.19f);
            const auto stroke = colour::raised.interpolatedWith (colour::text, 0.27f);

            if (drawOuterChassis)
            {
                const auto r = bounds.toFloat();
                const float rad = std::clamp (14.0f * s, 6.0f, 22.0f);
                g.setColour (colour::canvas);
                g.fillRect (bounds);
                g.setColour (colour::panel);
                g.fillRoundedRectangle (r.reduced (0.5f), rad);

                // Header strip (y=0..58)
                const float hdrH = 58.0f * sy;
                {
                    juce::Graphics::ScopedSaveState clip (g);
                    juce::Path frameClip;
                    frameClip.addRoundedRectangle (r.reduced (1.0f), std::max (2.0f, rad - 1.0f));
                    g.reduceClipRegion (frameClip);
                    g.setColour (colour::raised);
                    g.fillRect (r.getX(), r.getY(), r.getWidth(), hdrH);
                }
                g.setColour (hair);
                g.drawLine (r.getX() + 2.0f * sx, r.getY() + hdrH, r.getRight() - 2.0f * sx, r.getY() + hdrH, 1.0f);
                g.drawLine (r.getX() + 12.0f * sx, r.getY() + 548.0f * sy, r.getRight() - 12.0f * sx, r.getY() + 548.0f * sy, 1.0f);

                g.setColour (stroke);
                g.drawRoundedRectangle (r.reduced (0.6f), rad, 1.2f);
            }

            // Header Identity Badge (14.5, 11.2, 36.8, 36.8)
            const auto badge = juce::Rectangle<float> (bounds.getX() + 14.5f * sx,
                                                       bounds.getY() + 11.2f * sy,
                                                       36.8f * s, 36.8f * s);
            const float badgeRad = std::clamp (8.9f * s, 4.0f, 13.0f);
            g.setColour (colour::raised.interpolatedWith (colour::accent, 0.10f));
            g.fillRoundedRectangle (badge, badgeRad);
            g.setColour (colour::raised.interpolatedWith (colour::accent, 0.30f));
            g.drawRoundedRectangle (badge.reduced (0.5f), badgeRad, 1.0f);
            tabler::draw (g, familyIcon (fxType), badge.withSizeKeepingCentre (22.0f * s, 22.0f * s), colour::accent, 1.85f);

            // Title + Short Subtitle
            const float tx = badge.getRight() + 10.0f * sx;
            const float tw = std::max (50.0f, (bounds.getX() + 236.0f * sx) - tx);
            const bool small = s < 0.70f;
            g.setColour (colour::text);
            g.setFont (font (std::clamp ((small ? 20.0f : 18.5f) * s, 10.5f, 34.0f), Weight::semibold));
            g.drawFittedText (dsp::displayName (fxType),
                              juce::Rectangle<int> (juce::roundToInt (tx),
                                                    bounds.getY() + juce::roundToInt ((small ? 14.0f : 10.0f) * sy),
                                                    juce::roundToInt (tw),
                                                    std::max (14, juce::roundToInt ((small ? 30.0f : 22.0f) * sy))),
                              juce::Justification::centredLeft, 1, 0.72f);

            if (! small)
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (11.8f * s, 8.0f, 22.0f), Weight::medium));
                g.drawText (shortSubtitle (fxType),
                            juce::Rectangle<int> (juce::roundToInt (tx), bounds.getY() + juce::roundToInt (32.0f * sy),
                                                  juce::roundToInt (tw), std::max (12, juce::roundToInt (16.0f * sy))),
                            juce::Justification::centredLeft, true);
            }

            // Header vertical dividers (between Restore & A/B, and between Copy & Active)
            g.setColour (hair);
            g.drawLine (bounds.getX() + 614.0f * sx, bounds.getY() + 14.5f * sy,
                        bounds.getX() + 614.0f * sx, bounds.getY() + 44.5f * sy, 1.0f);
            g.drawLine (bounds.getX() + 799.0f * sx, bounds.getY() + 14.5f * sy,
                        bounds.getX() + 799.0f * sx, bounds.getY() + 44.5f * sy, 1.0f);
            return;
        }

        if (compact960x654Mode)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
            const float s = std::min (sx, sy);

            if (drawOuterChassis)
            {
                const auto r = bounds.toFloat();
                const float rad = std::clamp (14.0f * s, 6.0f, 24.0f);
                g.setColour (colour::canvas);
                g.fillRect (bounds);
                g.setColour (colour::panel);
                g.fillRoundedRectangle (r.reduced (0.5f), rad);
                g.setColour (colour::line);
                g.drawRoundedRectangle (r.reduced (0.5f), rad, std::max (1.0f, 1.2f * s));
            }

            // Header bar (0..58)
            const float hdrH = 58.0f * sy;
            const float hdrRad = std::clamp (12.0f * s, 5.0f, 20.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (bounds.getX() + 1.5f * sx, bounds.getY() + 1.5f * sy,
                                    bounds.getWidth() - 3.0f * sx, hdrH - 1.5f * sy, hdrRad);
            g.fillRect (bounds.getX() + 1.5f * sx, bounds.getY() + hdrH * 0.55f,
                        bounds.getWidth() - 3.0f * sx, hdrH * 0.45f);
            g.setColour (colour::hairline);
            g.drawLine (bounds.getX() + 3.0f * sx, bounds.getY() + hdrH,
                        bounds.getRight() - 3.0f * sx, bounds.getY() + hdrH, std::max (1.0f, s));

            // Identity badge (x=14.5, y=11.2, 36.8x36.8, rx=9)
            const auto badge = juce::Rectangle<float> (bounds.getX() + 14.5f * sx,
                                                       bounds.getY() + 11.2f * sy,
                                                       36.8f * s, 36.8f * s);
            const float badgeRad = std::clamp (9.0f * s, 4.0f, 14.0f);
            g.setColour (colour::raised.interpolatedWith (colour::accent, 0.12f));
            g.fillRoundedRectangle (badge, badgeRad);
            g.setColour (colour::raised.interpolatedWith (colour::accent, 0.34f));
            g.drawRoundedRectangle (badge.reduced (0.5f), badgeRad, 1.0f);
            tabler::draw (g, familyIcon (fxType), badge.withSizeKeepingCentre (22.0f * s, 22.0f * s), colour::accent, 1.85f);

            // Title + subtitle
            const float tx = badge.getRight() + 10.0f * s;
            const float tw = std::max (50.0f, (bounds.getX() + 234.0f * sx) - tx);
            const bool compactTitle = uiScale < 0.70f;
            g.setColour (colour::text);
            g.setFont (currentLook().editorialHeadings ? displayFont (std::clamp ((compactTitle ? 20.0f : 18.8f) * s, 11.0f, 34.0f))
                                                       : font (std::clamp ((compactTitle ? 20.0f : 18.8f) * s, 11.0f, 34.0f), Weight::semibold));
            g.drawFittedText (dsp::displayName (fxType),
                              juce::Rectangle<int> (juce::roundToInt (tx),
                                                    bounds.getY() + juce::roundToInt ((compactTitle ? 15.0f : 10.0f) * sy),
                                                    juce::roundToInt (tw),
                                                    std::max (12, juce::roundToInt (23.0f * sy))),
                              juce::Justification::centredLeft, 1, 0.72f);
            if (! compactTitle)
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (11.8f * s, 8.0f, 22.0f), Weight::medium));
                g.drawText (shortSubtitle (fxType),
                            juce::Rectangle<int> (juce::roundToInt (tx),
                                                  bounds.getY() + juce::roundToInt (32.0f * sy),
                                                  juce::roundToInt (tw),
                                                  std::max (10, juce::roundToInt (16.0f * sy))),
                            juce::Justification::centredLeft, true);
            }

            // Header vertical dividers
            g.setColour (colour::hairline);
            g.drawLine (bounds.getX() + 614.0f * sx, bounds.getY() + 14.5f * sy,
                        bounds.getX() + 614.0f * sx, bounds.getY() + 44.5f * sy, std::max (1.0f, s));
            g.drawLine (bounds.getX() + 799.0f * sx, bounds.getY() + 14.5f * sy,
                        bounds.getX() + 799.0f * sx, bounds.getY() + 44.5f * sy, std::max (1.0f, s));

            // Footer top hairline at y = 617
            g.drawLine (bounds.getX() + 12.0f * sx, bounds.getY() + 617.0f * sy,
                        bounds.getRight() - 12.0f * sx, bounds.getY() + 617.0f * sy, std::max (1.0f, s));
            return;
        }

        if (drawOuterChassis)
            paintChassis (g, bounds, scale);

        if (mrEqLayout)
        {
            const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (baseWidth);
            const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (baseHeight);
            const float s = std::min (sx, sy);
            const auto hair = colour::panel.interpolatedWith (colour::text, 0.19f);

            const float hdrH = 68.0f * sy;
            const float rad = std::clamp (15.0f * s, 6.0f, 22.0f);
            g.setColour (colour::raised);
            g.fillRoundedRectangle (juce::Rectangle<float> (static_cast<float> (bounds.getX()) + 1.5f,
                                                            static_cast<float> (bounds.getY()) + 1.5f,
                                                            static_cast<float> (bounds.getWidth()) - 3.0f,
                                                            hdrH),
                                    rad);
            g.fillRect (juce::Rectangle<float> (static_cast<float> (bounds.getX()) + 1.5f,
                                                static_cast<float> (bounds.getY()) + hdrH * 0.55f,
                                                static_cast<float> (bounds.getWidth()) - 3.0f,
                                                hdrH * 0.45f));
            g.setColour (hair);
            g.drawHorizontalLine (bounds.getY() + juce::roundToInt (hdrH),
                                  static_cast<float> (bounds.getX()) + 2.0f,
                                  static_cast<float> (bounds.getRight()) - 2.0f);

            g.drawVerticalLine (bounds.getX() + juce::roundToInt (641.0f * sx),
                                bounds.getY() + 19.0f * sy, bounds.getY() + 51.0f * sy);
            g.drawVerticalLine (bounds.getX() + juce::roundToInt (817.0f * sx),
                                bounds.getY() + 19.0f * sy, bounds.getY() + 51.0f * sy);

            const auto badge = juce::Rectangle<float> (bounds.getX() + 16.0f * sx,
                                                       bounds.getY() + 15.0f * sy,
                                                       40.0f * s, 40.0f * s);
            const float badgeRad = std::clamp (10.0f * s, 4.0f, 14.0f);
            g.setColour (colour::raised.interpolatedWith (colour::accent, 0.11f));
            g.fillRoundedRectangle (badge, badgeRad);
            g.setColour (colour::raised.interpolatedWith (colour::accent, 0.30f));
            g.drawRoundedRectangle (badge.reduced (0.5f), badgeRad, 1.0f);
            tabler::draw (g, familyIcon (fxType), badge.withSizeKeepingCentre (24.0f * s, 24.0f * s), colour::accent, 1.85f);

            const bool compact = uiScale < 0.70f;
            const float tx = bounds.getX() + 67.0f * sx;
            const float tw = std::max (50.0f, (bounds.getX() + 216.0f * sx) - tx);
            g.setColour (colour::text);
            g.setFont (currentLook().editorialHeadings ? displayFont (std::clamp ((compact ? 22.0f : 20.0f) * s, 11.0f, 28.0f))
                                                       : font (std::clamp ((compact ? 21.0f : 19.0f) * s, 11.0f, 26.0f), Weight::semibold));
            g.drawFittedText (dsp::displayName (fxType),
                              juce::Rectangle<int> (juce::roundToInt (tx),
                                                    bounds.getY() + juce::roundToInt ((compact ? 21.0f : 14.0f) * sy),
                                                    juce::roundToInt (tw),
                                                    std::max (13, juce::roundToInt (24.0f * sy))),
                              juce::Justification::centredLeft, 1, 0.75f);

            if (! compact)
            {
                g.setColour (colour::textDim);
                g.setFont (font (std::clamp (11.8f * s, 8.0f, 15.0f), Weight::medium));
                const juce::String sub = subtitleOverride.isNotEmpty() ? subtitleOverride : juce::String (shortSubtitle (fxType));
                g.drawText (sub,
                            juce::Rectangle<int> (juce::roundToInt (tx),
                                                  bounds.getY() + juce::roundToInt (38.0f * sy),
                                                  juce::roundToInt (tw),
                                                  std::max (12, juce::roundToInt (17.0f * sy))),
                            juce::Justification::centredLeft, true);
            }

            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (11.5f * s, 8.0f, 14.0f), Weight::semibold));
            g.drawText ("v5.1",
                        juce::Rectangle<int> (bounds.getX() + juce::roundToInt (205.0f * sx),
                                              bounds.getY() + juce::roundToInt (26.0f * sy),
                                              juce::roundToInt (42.0f * sx),
                                              std::max (12, juce::roundToInt (18.0f * sy))),
                        juce::Justification::centredRight, true);

            g.setColour (hair);
            g.drawHorizontalLine (bounds.getY() + juce::roundToInt (594.0f * sy),
                                  bounds.getX() + 12.0f * sx,
                                  bounds.getRight() - 12.0f * sx);
            return;
        }

        const float sx = static_cast<float> (bounds.getWidth()) / static_cast<float> (standardWidth);
        const float sy = static_cast<float> (bounds.getHeight()) / static_cast<float> (standardHeight);
        const float s = std::min (sx, sy);

        // 1. Header Identity Badge (x=18, y=19, 41x41, rx=11)
        const auto badge = juce::Rectangle<float> (bounds.getX() + 18.0f * sx,
                                                   bounds.getY() + 19.0f * sy,
                                                   41.0f * s, 41.0f * s);
        const float badgeRad = std::clamp (11.0f * s, 5.0f, 14.0f);
        g.setColour (colour::control);
        g.fillRoundedRectangle (badge, badgeRad);
        g.setColour (colour::line);
        g.drawRoundedRectangle (badge.reduced (0.5f), badgeRad, 1.0f);
        tabler::draw (g, familyIcon (fxType), badge.withSizeKeepingCentre (24.0f * s, 24.0f * s), colour::accent, 1.85f);

        // 2. Title + Short Subtitle (x=70..260)
        const float tx = badge.getRight() + 11.0f * s;
        const float tw = std::max (60.0f, (bounds.getX() + 260.0f * sx) - tx);
        g.setColour (colour::text);
        g.setFont (currentLook().editorialHeadings ? displayFont (std::clamp (22.0f * s, 13.0f, 28.0f))
                                                   : font (std::clamp (20.5f * s, 12.0f, 26.0f), Weight::semibold));
        g.drawFittedText (dsp::displayName (fxType),
                          juce::Rectangle<int> (juce::roundToInt (tx), bounds.getY() + juce::roundToInt (16.0f * sy),
                                                juce::roundToInt (tw), std::max (14, juce::roundToInt (25.0f * sy))),
                          juce::Justification::centredLeft, 1, 0.72f);

        g.setColour (colour::textDim);
        g.setFont (font (std::clamp (12.0f * s, 8.5f, 15.0f), Weight::medium));
        g.drawText (shortSubtitle (fxType),
                    juce::Rectangle<int> (juce::roundToInt (tx), bounds.getY() + juce::roundToInt (41.0f * sy),
                                          juce::roundToInt (tw), std::max (12, juce::roundToInt (18.0f * sy))),
                    juce::Justification::centredLeft, true);

        // 3. Unified Footer bar middle metadata + right family label
        const int footH = std::max (28, juce::roundToInt (static_cast<float> (footerHeight) * sy));
        const int footY = bounds.getBottom() - footH - std::max (2, juce::roundToInt (6.0f * sy));
        const int midLeft = controlsBtn->getRight() + std::max (10, juce::roundToInt (14.0f * sx));
        const int famW = std::clamp (juce::roundToInt (78.0f * sx), 52, 104);
        const int famX = zoomBtn.getX() - famW - 6;
        const int midRight = dsp::supportsSidechain (fxType) ? (keyBox.getX() - 8) : (famX - 8);

        if (midRight > midLeft + 40)
        {
            auto mid = juce::Rectangle<int> (midLeft, footY, midRight - midLeft, footH);
            const float fIconSz = std::clamp (15.0f * s, 10.0f, 18.0f);
            tabler::draw (g, familyIcon (fxType),
                          mid.removeFromLeft (juce::roundToInt (fIconSz + 4.0f)).toFloat().withSizeKeepingCentre (fIconSz, fIconSz),
                          colour::textDim, 1.6f);
            mid.removeFromLeft (4);
            g.setColour (colour::textDim);
            g.setFont (font (std::clamp (12.0f * s, 9.0f, 14.0f), Weight::medium));
            g.drawText (juce::String (shortSubtitle (fxType)) + "  |  " + channelLabel(),
                        mid, juce::Justification::centredLeft, true);
        }

        // Family label right of middle, left of Zoom button
        g.setColour (colour::textFaint);
        g.setFont (font (std::clamp (12.0f * s, 9.0f, 14.0f), Weight::semibold));
        g.drawText (familyLabel (fxType),
                    juce::Rectangle<int> (famX, footY, famW, footH),
                    juce::Justification::centredRight, true);
    }

    // ---------------------------------------------------------------------- static metadata & DSP math
    tabler::Icon PluginChrome::familyIcon (dsp::EffectType t) noexcept
    {
        switch (t)
        {
            case dsp::EffectType::eq:
            case dsp::EffectType::studioEq:
            case dsp::EffectType::mrToneEq:
            case dsp::EffectType::mrToneShaper:
            case dsp::EffectType::mrPoorManTec:
            case dsp::EffectType::mrSolidEq:
            case dsp::EffectType::mrFabPi:
            case dsp::EffectType::mrClarAir:
                return tabler::Icon::sliders;

            case dsp::EffectType::filter:
            case dsp::EffectType::mrDenoise:
            case dsp::EffectType::mrSoother:
                return tabler::Icon::filter;

            case dsp::EffectType::compressor:
            case dsp::EffectType::fetCompressor:
            case dsp::EffectType::optoLeveler:
            case dsp::EffectType::gate:
            case dsp::EffectType::limiter:
            case dsp::EffectType::deEsser:
            case dsp::EffectType::transientShaper:
            case dsp::EffectType::softClipper:
            case dsp::EffectType::mrGlue:
            case dsp::EffectType::mrMuComp:
            case dsp::EffectType::mrDiodeCrush:
            case dsp::EffectType::mrCompero:
            case dsp::EffectType::mrOss:
            case dsp::EffectType::mrMultiComp:
            case dsp::EffectType::mrVocalRider:
            case dsp::EffectType::mrBritie:
                return tabler::Icon::gauge;

            case dsp::EffectType::saturator:
            case dsp::EffectType::mrTape:
            case dsp::EffectType::mrMachinist:
            case dsp::EffectType::mrBoss:
            case dsp::EffectType::mrLovendor:
            case dsp::EffectType::mrAmp:
                return tabler::Icon::tape;

            case dsp::EffectType::mrAir:
                return tabler::Icon::sparkles;

            case dsp::EffectType::reverb:
            case dsp::EffectType::spaceReverb:
            case dsp::EffectType::delay:
            case dsp::EffectType::echoDelay:
            case dsp::EffectType::chorus:
            case dsp::EffectType::phaser:
            case dsp::EffectType::pitchShift:
            case dsp::EffectType::mrDoubler:
            case dsp::EffectType::mrFlanger:
            case dsp::EffectType::mrTremolo:
            case dsp::EffectType::mrAutoPitch:
            case dsp::EffectType::mrSpectralDelay:
            case dsp::EffectType::mrGranular:
                return tabler::Icon::waveform;

            case dsp::EffectType::mrTuner:
            case dsp::EffectType::mrUtility:
                return tabler::Icon::sliders;
        }
        return tabler::Icon::sliders;
    }

    const char* PluginChrome::familyLabel (dsp::EffectType t) noexcept
    {
        switch (t)
        {
            case dsp::EffectType::eq:
            case dsp::EffectType::studioEq:
            case dsp::EffectType::filter:
            case dsp::EffectType::mrToneEq:
            case dsp::EffectType::mrToneShaper:
            case dsp::EffectType::mrPoorManTec:
            case dsp::EffectType::mrSolidEq:
            case dsp::EffectType::mrFabPi:
            case dsp::EffectType::mrClarAir:
                return "Tone";

            case dsp::EffectType::compressor:
            case dsp::EffectType::fetCompressor:
            case dsp::EffectType::optoLeveler:
            case dsp::EffectType::gate:
            case dsp::EffectType::limiter:
            case dsp::EffectType::deEsser:
            case dsp::EffectType::transientShaper:
            case dsp::EffectType::softClipper:
            case dsp::EffectType::mrGlue:
            case dsp::EffectType::mrMuComp:
            case dsp::EffectType::mrDiodeCrush:
            case dsp::EffectType::mrCompero:
            case dsp::EffectType::mrOss:
            case dsp::EffectType::mrMultiComp:
            case dsp::EffectType::mrVocalRider:
            case dsp::EffectType::mrBritie:
            case dsp::EffectType::mrSoother:
                return "Dynamics";

            case dsp::EffectType::reverb:
            case dsp::EffectType::spaceReverb:
            case dsp::EffectType::delay:
            case dsp::EffectType::echoDelay:
            case dsp::EffectType::mrSpectralDelay:
            case dsp::EffectType::mrGranular:
                return "Space";

            case dsp::EffectType::chorus:
            case dsp::EffectType::phaser:
            case dsp::EffectType::mrDoubler:
            case dsp::EffectType::mrFlanger:
            case dsp::EffectType::mrTremolo:
                return "Modulation";

            case dsp::EffectType::saturator:
            case dsp::EffectType::mrTape:
            case dsp::EffectType::mrMachinist:
            case dsp::EffectType::mrBoss:
            case dsp::EffectType::mrLovendor:
            case dsp::EffectType::mrAir:
            case dsp::EffectType::mrAmp:
                return "Color";

            case dsp::EffectType::pitchShift:
            case dsp::EffectType::mrAutoPitch:
                return "Pitch";

            case dsp::EffectType::mrDenoise:
            case dsp::EffectType::mrTuner:
            case dsp::EffectType::mrUtility:
                return "Utility";
        }
        return "Effect";
    }

    const char* PluginChrome::shortSubtitle (dsp::EffectType t) noexcept
    {
        switch (t)
        {
            case dsp::EffectType::eq:              return "Three-band equalizer";
            case dsp::EffectType::filter:          return "Resonant low-pass filter";
            case dsp::EffectType::compressor:      return "Soft-knee dynamics compressor";
            case dsp::EffectType::fetCompressor:   return "Fast FET peak compressor";
            case dsp::EffectType::optoLeveler:     return "Optical leveling amplifier";
            case dsp::EffectType::gate:            return "Noise gate with hold";
            case dsp::EffectType::limiter:         return "True-peak look-ahead limiter";
            case dsp::EffectType::deEsser:         return "Split-band sibilance controller";
            case dsp::EffectType::transientShaper: return "Attack and sustain shaper";
            case dsp::EffectType::softClipper:     return "4x oversampled peak clipper";
            case dsp::EffectType::spaceReverb:     return "Return reverb with ducking";
            case dsp::EffectType::echoDelay:       return "Multi-mode character delay";
            case dsp::EffectType::reverb:          return "Stereo room and hall reverb";
            case dsp::EffectType::delay:           return "Tempo-synced stereo delay";
            case dsp::EffectType::chorus:          return "Dual-voice stereo chorus";
            case dsp::EffectType::phaser:          return "Six-stage swept phaser";
            case dsp::EffectType::saturator:       return "Warm tape-style drive";
            case dsp::EffectType::pitchShift:      return "Real-time pitch shifter";
            case dsp::EffectType::mrAmp:           return "Guitar amp + cabinet IR";
            case dsp::EffectType::mrTape:          return "Magnetic tape machine";
            case dsp::EffectType::mrToneEq:        return "Baxandall shelf equalizer";
            case dsp::EffectType::mrToneShaper:    return "Passive tilt tone shaper";
            case dsp::EffectType::mrPoorManTec:    return "Passive program equalizer";
            case dsp::EffectType::mrSolidEq:       return "Four-band console EQ";
            case dsp::EffectType::mrGlue:          return "VCA bus glue compressor";
            case dsp::EffectType::mrMultiComp:     return "3-band LR4 multiband comp";
            case dsp::EffectType::mrVocalRider:    return "Phrase-aware vocal rider";
            case dsp::EffectType::mrDoubler:       return "Dual-voice vocal doubler";
            case dsp::EffectType::mrFlanger:       return "Zero-latency stereo flanger";
            case dsp::EffectType::mrTremolo:       return "Beat-locked tremolo + autopan";
            case dsp::EffectType::mrDenoise:       return "Spectral stationary denoiser";
            case dsp::EffectType::mrTuner:         return "Monophonic precision tuner";
            case dsp::EffectType::mrUtility:       return "Calibrated stereo utility";
            case dsp::EffectType::mrSpectralDelay: return "3-region multiband delay";
            case dsp::EffectType::mrGranular:      return "Live granular texture cloud";
            case dsp::EffectType::mrLovendor:      return "Parallel DI color & bass harmonics";
            case dsp::EffectType::mrAir:           return "Dynamic presence and air";
            case dsp::EffectType::mrClarAir:       return "Parallel top-end EQ";
            default:                               return dsp::describe (t);
        }
    }

    std::vector<size_t> PluginChrome::primaryParamIndices (dsp::EffectType t)
    {
        const auto& specs = dsp::paramSpecs (t);
        if (specs.size() <= 6u)
        {
            std::vector<size_t> all (specs.size());
            for (size_t i = 0; i < specs.size(); ++i)
                all[i] = i;
            return all;
        }
        auto pickIds = [&specs] (std::initializer_list<const char*> ids) -> std::vector<size_t>
        {
            std::vector<size_t> out;
            for (const char* id : ids)
            {
                for (size_t i = 0; i < specs.size(); ++i)
                {
                    if (std::string_view (specs[i].id) == id)
                    {
                        out.push_back (i);
                        break;
                    }
                }
            }
            for (size_t i = 0; i < specs.size() && out.size() < 6u; ++i)
                if (std::find (out.begin(), out.end(), i) == out.end())
                    out.push_back (i);
            return out;
        };

        switch (t)
        {
            case dsp::EffectType::eq:
                // Low cut, Low, Mid freq, Mid, High, High cut (Mid width reachable in Controls - 7)
                return pickIds ({ "lowCut", "lowGain", "midFreq", "midGain", "highGain", "highCut" });
            case dsp::EffectType::compressor:
                return pickIds ({ "threshold", "ratio", "attack", "release", "makeup", "mix" });
            case dsp::EffectType::delay:
                return pickIds ({ "time", "feedback", "tone", "pingPong", "sync", "mix" });
            case dsp::EffectType::spaceReverb:
                return pickIds ({ "algorithm", "decay", "predelay", "damping", "lowCut", "mix" });
            case dsp::EffectType::echoDelay:
                return pickIds ({ "character", "mode", "beatsLeft", "beatsRight", "feedback", "mix" });
            default:
                return { 0, 1, 2, 3, 4, 5 };
        }
    }

    juce::String PluginChrome::formatParamValue (const dsp::ParamSpec& s, double v)
    {
        if (dsp::choiceCount (s) > 0)
            return juce::String::fromUTF8 (dsp::choiceName (s, static_cast<float> (v)).c_str());
        if (s.toggle)
            return v >= 0.5 ? "On" : "Off";
        const juce::String unit (s.unit);
        if (unit == "s")
            return juce::String (v, v < 10.0 ? 2 : 1) + " s";
        if (unit == "%")
        {
            const double pct = (s.max > 2.0f || s.min < -2.0f) ? v : (v * 100.0);
            return juce::String (juce::roundToInt (pct)) + "%";
        }
        if (unit == "Hz")
            return v >= 1000.0 ? juce::String (v / 1000.0, v >= 10000.0 ? 1 : 2) + " kHz"
                 : v < 10.0 ? juce::String (v, 2) + " Hz" : juce::String (juce::roundToInt (v)) + " Hz";
        if (unit == "ms")
            return juce::String (v, v < 10.0 ? 1 : 0) + " ms";
        if (unit == "dB")
            return (v > 0.05 ? "+" : "") + juce::String (v, 1) + " dB";
        if (unit == "st")
            return (std::round (v) > 0.0 ? "+" : "") + juce::String (juce::roundToInt (v)) + " st";
        if (unit == "ct")
            return (v > 0.5 ? "+" : "") + juce::String (juce::roundToInt (v)) + " ct";
        if (unit == ":1")
            return juce::String (v, 1) + ":1";
        if (unit == "beats")
        {
            static const std::pair<double, const char*> names[] = {
                { 0.0625, "1/64" }, { 0.125, "1/32" }, { 0.25, "1/16" }, { 0.375, "1/16 dot" },
                { 0.5, "1/8" }, { 0.75, "1/8 dot" }, { 1.0, "1/4" }, { 1.5, "1/4 dot" }, { 2.0, "1/2" }
            };
            for (const auto& [beats, name] : names)
                if (std::abs (v - beats) < 0.01)
                    return name;
            return juce::String (v, 2) + " beats";
        }
        return juce::String (v, 2);
    }

    double PluginChrome::computeEqMagnitudeDb (double freqHz,
                                               float lowCutHz,
                                               float lowGainDb,
                                               float midFreqHz,
                                               float midGainDb,
                                               float midQ,
                                               float highGainDb,
                                               float highCutHz,
                                               double sampleRate) noexcept
    {
        const double nyquistSafe = sampleRate * 0.45;
        double magSq = 1.0;
        if (lowCutHz > 20.5f)
            magSq *= makeHighPass (sampleRate, lowCutHz, 0.7071).magnitudeSq (freqHz, sampleRate);
        magSq *= makeLowShelf (sampleRate, 120.0, lowGainDb).magnitudeSq (freqHz, sampleRate);
        magSq *= makePeak (sampleRate, std::min<double> (midFreqHz, nyquistSafe), midQ, midGainDb).magnitudeSq (freqHz, sampleRate);
        magSq *= makeHighShelf (sampleRate, std::min (8000.0, nyquistSafe), highGainDb).magnitudeSq (freqHz, sampleRate);
        if (highCutHz < 19900.0f && highCutHz < nyquistSafe)
            magSq *= makeLowPass (sampleRate, highCutHz, 0.7071).magnitudeSq (freqHz, sampleRate);
        return 10.0 * std::log10 (std::max (1.0e-12, magSq));
    }

    double PluginChrome::computeFilterMagnitudeDb (double freqHz,
                                                   float cutoffHz,
                                                   float resonance,
                                                   bool steep24dB,
                                                   double sampleRate) noexcept
    {
        const double m1 = makeLowPass (sampleRate, cutoffHz, resonance).magnitudeSq (freqHz, sampleRate);
        const double magSq = steep24dB ? (m1 * m1) : m1;
        return 10.0 * std::log10 (std::max (1.0e-12, magSq));
    }
}
