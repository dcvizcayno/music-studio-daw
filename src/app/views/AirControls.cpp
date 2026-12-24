#include "AirControls.h"

#include "../GuideLibrary.h"
#include "ViewUtils.h"

#include <cmath>

namespace ms::app
{
    using namespace ui;

    juce::String airMinus() { return juce::String::fromUTF8 ("\xE2\x88\x92"); }

    juce::String airNumber (float v, bool plus)
    {
        const auto r = std::round (v * 10.0f) * 0.1f;
        if (std::abs (r) < 0.05f)
            return "0.0";
        return (r < 0.0f ? airMinus() : plus ? juce::String ("+") : juce::String()) + juce::String (std::abs (r), 1);
    }

    std::optional<float> airTyped (const juce::String& typed)
    {
        const auto t = typed.replace (airMinus(), "-").replaceCharacter (',', '.').retainCharacters ("+-.0123456789");
        if (! t.containsAnyOf ("0123456789"))
            return std::nullopt;
        return t.getFloatValue();
    }

    // ---- Help -----------------------------------------------------------------------------------------

    namespace
    {
        /** The Help guide, drawn with the Look's colours. */
        struct HelpPage final : public juce::Component
        {
            explicit HelpPage (const model::guides::Guide& g) : guide (g) { setOpaque (true); }

            int layoutFor (int width)
            {
                blocks.clear();
                auto y = pad;
                const auto add = [&] (const std::string& text, const juce::Font& f, juce::Colour c, float gap)
                {
                    juce::AttributedString a;
                    a.setWordWrap (juce::AttributedString::byWord);
                    a.append (juce::String::fromUTF8 (text.c_str()), f, c);
                    juce::TextLayout l;
                    l.createLayout (a, static_cast<float> (std::max (200, width)) - 2.0f * pad);
                    const auto h = l.getHeight();
                    blocks.push_back ({ std::move (l), y });
                    y += h + gap;
                };
                add (guide.title, font (17.0f, Weight::semibold), colour::text, 6.0f);
                add (guide.summary, font (13.0f), colour::textDim, 14.0f);
                for (const auto& s : guide.steps)
                {
                    add (s.title, font (14.0f, Weight::semibold), colour::text, 3.0f);
                    add (s.body, font (13.0f), colour::textDim, s.hint.empty() ? 14.0f : 4.0f);
                    if (! s.hint.empty())
                        add (s.hint, font (12.0f), colour::textDim, 14.0f);
                }
                return juce::roundToInt (y + pad);
            }

            void paint (juce::Graphics& g) override
            {
                g.fillAll (colour::panel);
                for (const auto& b : blocks)
                    b.layout.draw (g, { pad, b.y, static_cast<float> (getWidth()) - 2.0f * pad, b.layout.getHeight() });
            }

            struct Block { juce::TextLayout layout; float y; };
            static constexpr float pad = 18.0f;
            const model::guides::Guide& guide;
            std::vector<Block> blocks;
        };

        struct HelpContent final : public juce::Component
        {
            explicit HelpContent (const model::guides::Guide& g) : page (g)
            {
                view.setViewedComponent (&page, false);
                view.setScrollBarsShown (true, false);
                view.setWantsKeyboardFocus (true);
                addAndMakeVisible (view);
            }
            ~HelpContent() override { view.setViewedComponent (nullptr, false); }

            void resized() override
            {
                view.setBounds (getLocalBounds());
                const auto w = view.getMaximumVisibleWidth();
                page.setSize (w, page.layoutFor (w));
            }
            void parentHierarchyChanged() override
            {
                if (isShowing())
                    view.grabKeyboardFocus();
            }

            HelpPage page;
            juce::Viewport view;
        };

        juce::Component::SafePointer<juce::DialogWindow>& helpWindow()
        {
            static juce::Component::SafePointer<juce::DialogWindow> w;
            return w;
        }
    }

    bool showAirGuide (juce::Component& over, const char* guideId, const juce::String& title)
    {
        static juce::String shownGuide;
        if (helpWindow() != nullptr)
        {
            if (shownGuide == guideId)
            {
                helpWindow()->toFront (true);
                return true;
            }
            helpWindow().deleteAndZero();
        }
        const auto* guide = guides::find (guideId);
        if (guide == nullptr)
            return false;
        auto content = std::make_unique<HelpContent> (*guide);
        const auto screen = activeMonitorArea (&over);
        content->setSize (std::max (320, std::min (640, screen.getWidth() - 80)), std::max (240, std::min (640, screen.getHeight() - 120)));
        juce::DialogWindow::LaunchOptions o;
        o.dialogTitle = title;
        o.dialogBackgroundColour = colour::panel;
        o.content.setOwned (content.release());
        o.componentToCentreAround = &over;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = true;
        helpWindow() = o.launchAsync();
        shownGuide = guideId;
        return true;
    }

    // ---- Dial -----------------------------------------------------------------------------------------

    void AirKnobLook::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float from, float to, juce::Slider& s)
    {
        const auto box = juce::Rectangle<int> (x, y, w, h).toFloat();
        const auto half = 0.5f * std::min (box.getWidth(), box.getHeight());
        const auto centre = box.getCentre();
        const auto r = half * 0.82f, k = half / 50.0f;
        const auto angle = from + pos * (to - from);
        const auto dark = currentLook().dark;
        const auto shade = colour::canvas.darker (dark ? 0.55f : 0.22f);
        const auto arc = owner.faceBypassed() ? colour::raised.interpolatedWith (colour::textDim, 0.69f) : colour::accent;
        const auto circle = [&] (float radius) { return juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (centre); };

        const int ticks = owner.faceCompact() ? 4 : 20;
        for (int i = 0; i <= ticks; ++i)
        {
            const auto a = from + (to - from) * static_cast<float> (i) / static_cast<float> (ticks);
            const auto major = owner.faceCompact() || i % 5 == 0;
            g.setColour (major ? colour::textDim : colour::raised.interpolatedWith (colour::text, 0.34f));
            g.drawLine ({ centre.getPointOnCircumference (r + 4.5f * k, a), centre.getPointOnCircumference (r + (major ? 8.4f : 6.4f) * k, a) },
                        std::max (0.8f, (major ? 1.4f : 1.0f) * k));
        }

        const auto stroke = [&] (float a, float b, juce::Colour c)
        {
            juce::Path p;
            p.addCentredArc (centre.x, centre.y, r, r, 0.0f, std::min (a, b), std::max (a, b), true);
            g.setColour (c);
            g.strokePath (p, juce::PathStrokeType (std::max (2.0f, 4.0f * k), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        };
        stroke (from, to, colour::raised.interpolatedWith (colour::text, 0.22f));
        const auto zero = from + static_cast<float> (s.valueToProportionOfLength (std::max (0.0, s.getMinimum()))) * (to - from);
        if (std::abs (angle - zero) > 0.01f)
            stroke (zero, angle, arc);

        g.setColour (shade);
        g.fillEllipse (circle (r * 0.90f));
        g.setGradientFill ({ colour::controlHover.interpolatedWith (colour::text, 0.36f), centre.x, centre.y - r,
                             colour::controlHover.interpolatedWith (colour::text, 0.12f), centre.x, centre.y + r, false });
        g.fillEllipse (circle (r * 0.86f));
        g.setGradientFill ({ colour::controlHover.brighter (dark ? 0.16f : 0.30f), centre.x, centre.y - r * 0.8f,
                             colour::controlHover.interpolatedWith (shade, dark ? 0.45f : 0.16f), centre.x, centre.y + r * 0.8f, false });
        g.fillEllipse (circle (r * 0.79f));

        const juce::Line<float> pointer (centre.getPointOnCircumference (r * 0.34f, angle), centre.getPointOnCircumference (r * 0.68f, angle));
        g.setColour (shade.withAlpha (0.9f));
        g.drawLine (pointer, std::max (2.4f, 5.4f * k));
        g.setColour (owner.faceBypassed() ? colour::textDim : colour::text);
        g.drawLine (pointer, std::max (1.6f, 3.4f * k));

        if (s.hasKeyboardFocus (false))
        {
            g.setColour (colour::accent);
            g.drawEllipse (circle (half - 1.0f), std::max (1.6f, 2.0f * k));
        }
    }

    // ---- Buttons --------------------------------------------------------------------------------------

    AirButton::AirButton (AirFace& v, const juce::String& label, const juce::String& tip) : juce::Button (label), owner (v), text (label)
    {
        setWantsKeyboardFocus (true);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setTitle (label);
        setTooltip (tip);
    }

    void AirButton::setText (const juce::String& t)
    {
        if (text != t) { text = t; setTitle (t); repaint(); }
    }

    void AirButton::setWarning (bool w)
    {
        if (warning != w) { warning = w; repaint(); }
    }

    void AirButton::paintButton (juce::Graphics& g, bool over, bool down)
    {
        const auto s = owner.faceScale();
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const auto on = getToggleState();
        auto fill = warning ? colour::danger.darker (0.28f) : on ? colour::accent : down ? colour::controlDown : over ? colour::controlHover : colour::control;
        if ((on || warning) && (over || down))
            fill = fill.brighter (0.1f);
        auto ink = warning ? textOnColour (fill) : on ? colour::onAccent : colour::text;
        if (! isEnabled())
        {
            fill = colour::raised;
            ink = colour::textDim;
        }
        const auto corner = std::clamp (6.0f * s, 3.0f, 11.0f);
        g.setColour (fill);
        g.fillRoundedRectangle (r, corner);
        g.setColour (warning ? colour::danger : on ? colour::accent : airButtonEdge());
        g.drawRoundedRectangle (r, corner, 1.0f);
        if (hasKeyboardFocus (false))
        {
            g.setColour (on ? colour::text : colour::accent);
            g.drawRoundedRectangle (r.reduced (1.0f), corner, 2.0f);
        }

        auto inner = r.reduced (std::max (2.0f, 7.0f * s), 0.0f);
        if (icon.has_value() && ! owner.faceCompact())
        {
            const auto size = 16.0f * s;
            tabler::draw (g, on && icon == tabler::Icon::lockOpen ? tabler::Icon::lock : *icon, inner.removeFromLeft (size).withSizeKeepingCentre (size, size), ink, 1.85f);
            inner.removeFromLeft (5.0f * s);
        }
        g.setColour (ink);
        g.setFont (font (std::clamp ((owner.faceCompact() ? 17.0f : 12.5f) * s, 9.0f, 25.0f), Weight::semibold));
        g.drawFittedText (text, inner.toNearestInt(), juce::Justification::centred, 1, 0.75f);
    }

    bool AirButton::keyPressed (const juce::KeyPress& k)
    {
        if (k != juce::KeyPress::spaceKey && k != juce::KeyPress::returnKey)
            return false;
        triggerClick();
        return true;
    }

    // ---- Typed values ---------------------------------------------------------------------------------

    AirReadout::AirReadout (AirFace& v, const juce::String& name, std::function<juce::String()> shown, std::function<juce::String()> typed,
                std::function<void (const juce::String&)> commit)
        : owner (v), shownText (std::move (shown)), typedText (std::move (typed)), onCommit (std::move (commit))
    {
        setWantsKeyboardFocus (true);
        setMouseCursor (juce::MouseCursor::IBeamCursor);
        setTitle ("Type " + name);
        setTooltip ("Click to type a value for " + name + ". Escape cancels.");
    }

    void AirReadout::paint (juce::Graphics& g)
    {
        if (editor != nullptr && editor->isVisible())
            return;
        const auto s = owner.faceScale();
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const auto corner = std::clamp (5.0f * s, 3.0f, 9.0f);
        g.setColour (colour::canvas);
        g.fillRoundedRectangle (r, corner);
        g.setColour (hasKeyboardFocus (false) ? colour::accent : isMouseOver() ? colour::textDim : airEdge());
        g.drawRoundedRectangle (r, corner, hasKeyboardFocus (false) ? 2.0f : 1.0f);
        g.setColour (owner.faceBypassed() ? colour::textDim : colour::text);
        g.setFont (monoFont (std::clamp ((owner.faceCompact() ? 17.0f : 13.5f) * s, 9.0f, 27.0f)));
        g.drawFittedText (shownText(), getLocalBounds().reduced (2, 0), juce::Justification::centred, 1, 0.75f);
    }

    void AirReadout::mouseDown (const juce::MouseEvent& e)
    {
        if (e.mods.isLeftButtonDown())
            open();
    }

    bool AirReadout::keyPressed (const juce::KeyPress& k)
    {
        if (k != juce::KeyPress::returnKey && k != juce::KeyPress::spaceKey)
            return false;
        open();
        return true;
    }

    void AirReadout::open()
    {
        if (editor == nullptr)
        {
            editor = std::make_unique<juce::TextEditor>();
            editor->setJustification (juce::Justification::centred);
            editor->setSelectAllWhenFocused (true);
            editor->onReturnKey = [this] { close (true); };
            editor->onEscapeKey = [this] { close (false); };
            editor->onFocusLost = [this] { close (true); };
            addChildComponent (*editor);
        }
        editor->setFont (monoFont (std::clamp (13.0f * owner.faceScale(), 9.0f, 26.0f)));
        editor->setColour (juce::TextEditor::backgroundColourId, colour::canvas);
        editor->setColour (juce::TextEditor::textColourId, colour::text);
        editor->setColour (juce::TextEditor::outlineColourId, colour::accent);
        editor->setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
        editor->setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
        editor->setColour (juce::TextEditor::highlightedTextColourId, colour::text);
        editor->setBounds (getLocalBounds().reduced (1));
        opened = typedText();
        editor->setText (opened, false);
        editor->setVisible (true);
        editor->grabKeyboardFocus();
        editor->selectAll();
        repaint();
    }

    void AirReadout::close (bool keep)
    {
        if (editor == nullptr || ! editor->isVisible())
            return;
        const auto typed = editor->getText();
        editor->setVisible (false);
        if (keep && typed != opened)
            onCommit (typed);
        repaint();
    }

    // ---- Match ----------------------------------------------------------------------------------------

    void LoudnessMatch::start (const dsp::Effect& fx, double sampleRate)
    {
        in.prepare (sampleRate);
        out.prepare (sampleRate);
        for (auto& b : buffer)
            b.resize (static_cast<size_t> (dsp::InsertTap::maxRead));
        heard = 0.0;
        startedMs = juce::Time::getMillisecondCounterHiRes();
        from = fx.insertTap().position();
        listening = true;
    }

    LoudnessMatch::State LoudnessMatch::pump (const dsp::Effect* fx, double sampleRate)
    {
        if (! listening || fx == nullptr)
        {
            listening = false;
            return State::idle;
        }
        constexpr double seconds = 3.0, giveUpMs = 8000.0;
        auto& b = buffer;
        const auto got = fx->insertTap().read (from, dsp::InsertTap::maxRead, b[0].data(), b[1].data(), b[2].data(), b[3].data());
        const auto loud = [] (float v) { return std::abs (v) > 1.0e-4f; };
        if (std::any_of (b[0].begin(), b[0].begin() + got, loud) || std::any_of (b[1].begin(), b[1].begin() + got, loud))
        {
            in.process (b[0].data(), b[1].data(), got);
            out.process (b[2].data(), b[3].data(), got);
            heard += got / std::max (8000.0, sampleRate);
        }
        if (heard < seconds && juce::Time::getMillisecondCounterHiRes() - startedMs <= giveUpMs + heard * 1000.0)
            return State::listening;
        listening = false;
        return heard >= seconds ? State::done : State::gaveUp;
    }

    float LoudnessMatch::matchedGain (float gainDb, float inputLufs, float outputLufs) noexcept
    {
        return std::clamp (std::round ((gainDb + inputLufs - outputLufs) * 10.0f) * 0.1f, -12.0f, 12.0f);
    }
}
