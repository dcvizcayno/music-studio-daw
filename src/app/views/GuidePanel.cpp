#include "GuidePanel.h"

#include "../GuideLibrary.h"

namespace ms::app
{
    using namespace ui;
    namespace mg = model::guides;

    namespace
    {
        constexpr int headerHeight = 52;
        constexpr int pad = space::md;
        constexpr int numberSize = 24;

        juce::String str (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        /** Height of wrapped text in a width. */
        float textHeight (const juce::String& text, const juce::Font& f, float width)
        {
            if (text.isEmpty() || width <= 0.0f)
                return 0.0f;
            juce::AttributedString a;
            a.append (text, f);
            a.setLineSpacing (2.0f);
            juce::TextLayout layout;
            layout.createLayout (a, width);
            return std::ceil (layout.getHeight());
        }

        void drawWrapped (juce::Graphics& g, const juce::String& text, const juce::Font& f, juce::Colour c, juce::Rectangle<float> area)
        {
            juce::AttributedString a;
            a.append (text, f, c);
            a.setLineSpacing (2.0f);
            juce::TextLayout layout;
            layout.createLayout (a, area.getWidth());
            layout.draw (g, area);
        }

        juce::String topicName (const std::string& topic)
        {
            if (topic == "mastering") return "Mastering";
            if (topic == "mixing")    return "Mixing";
            if (topic == "synth")     return "Sound design";
            if (topic == "beats")     return "Beatmaking";
            return "Guide";
        }
    }

    // ------------------------------------------------------------------ a guide in the list
    class GuidePanel::GuideCard final : public juce::Component
    {
    public:
        GuideCard (GuidePanel& p, const mg::Guide& g) : owner (p), guide (g)
        {
            setTitle (str (g.title));
            setWantsKeyboardFocus (true);
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        int heightFor (int width) const
        {
            return static_cast<int> (pad + 16 + 4 + 18 + 6 + textHeight (str (guide.summary), font (type::label), static_cast<float> (width - pad * 2)) + pad + 8);
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (0.5f, 4.0f);
            const auto hover = isMouseOver() || hasKeyboardFocus (false);
            drawCard (g, r, hover ? colour::accent : colour::line, size::radius);
            auto inner = r.reduced (static_cast<float> (pad));

            const auto& project = owner.studio.project();
            const auto done = mg::doneCount (project, guide);
            const auto total = static_cast<int> (guide.steps.size());

            auto top = inner.removeFromTop (16.0f);
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption, Weight::semibold));
            g.drawText (topicName (guide.topic).toUpperCase(), top, juce::Justification::centredLeft);
            g.setFont (monoFont (type::caption));
            g.setColour (done == total ? colour::success : colour::textDim);
            g.drawText (juce::String (done) + " of " + juce::String (total), top, juce::Justification::centredRight);
            inner.removeFromTop (4.0f);

            g.setColour (colour::text);
            g.setFont (font (type::body + 1.0f, Weight::semibold));
            g.drawText (str (guide.title), inner.removeFromTop (18.0f), juce::Justification::centredLeft, true);
            inner.removeFromTop (6.0f);
            drawWrapped (g, str (guide.summary), font (type::label), colour::textDim, inner);

            // Progress along the bottom edge.
            auto bar = r.reduced (static_cast<float> (pad), 0.0f).removeFromBottom (static_cast<float> (pad) * 0.5f).removeFromTop (3.0f);
            g.setColour (colour::control);
            g.fillRoundedRectangle (bar, 1.5f);
            if (total > 0 && done > 0)
            {
                g.setColour (colour::accent);
                g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * static_cast<float> (done) / static_cast<float> (total)), 1.5f);
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void focusGained (FocusChangeType) override { repaint(); }
        void focusLost (FocusChangeType) override { repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! e.mouseWasDraggedSinceMouseDown())
                open();
        }
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::returnKey || k == juce::KeyPress::spaceKey)
            {
                open();
                return true;
            }
            return false;
        }

    private:
        void open()
        {
            juce::Component::SafePointer<GuidePanel> safe (&owner);
            const auto id = guide.id;
            juce::MessageManager::callAsync ([safe, id] { if (safe != nullptr) safe->openGuide (id); });
        }

        GuidePanel& owner;
        const mg::Guide& guide;
    };

    // ------------------------------------------------------------------ one step of a guide
    class GuidePanel::StepRow final : public juce::Component
    {
    public:
        StepRow (GuidePanel& p, const mg::Guide& g, int stepIndex, bool isOpen)
            : owner (p), guide (g), index (stepIndex), open (isOpen)
        {
            const auto& step = guide.steps[static_cast<size_t> (index)];
            setTitle (str (step.title));
            setMouseCursor (open ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
            if (! open)
                return;

            // Clicks run after the row may have been rebuilt, so they hold only the panel
            // (checked before every call) and copies of what they need, never this row.
            auto* panel = &owner;
            if (! step.showMe.empty())
                addButton ("Show me", "Opens the part of the app this step is about", [panel, view = step.showMe]
                {
                    if (panel->onShowMe) panel->onShowMe (view);
                });
            for (const auto& a : step.actions)
                addButton (str (a.label), {}, [panel, id = a.id]
                {
                    if (panel->onAction) panel->onAction (id);
                });

            const auto passes = mg::evaluate (owner.studio.project(), step.check).value_or (false);
            if (! passes)
            {
                const auto ticked = mg::isTicked (owner.studio.project(), guide.id, step.id);
                addButton (ticked ? "Not done yet" : (step.check.empty() || step.check == "manual" ? "Mark done" : "Skip this step"),
                           ticked ? "Untick this step" : "Tick this step by hand", [panel, ticked, gid = guide.id, sid = step.id]
                {
                    auto& studio = panel->studio;
                    studio.checkpoint();
                    if (mg::setTicked (studio.project(), gid, sid, ! ticked))
                        studio.changed();
                });
            }
        }

        int heightFor (int width) const
        {
            const auto& step = guide.steps[static_cast<size_t> (index)];
            const auto textW = static_cast<float> (width - pad * 2 - numberSize - space::sm - 2);
            if (! open)
                return 44;
            auto h = static_cast<float> (pad) + 18.0f + 4.0f + textHeight (str (step.body), font (type::label), textW);
            if (! buttons.empty())
                h += static_cast<float> (space::sm) + static_cast<float> (buttonRows (static_cast<int> (textW)) * (size::controlHeight + space::xs));
            if (! step.hint.empty())
                h += static_cast<float> (space::xs) + textHeight (str (step.hint), font (type::caption), textW);
            return static_cast<int> (h) + pad + 4;
        }

        void resized() override
        {
            const auto& step = guide.steps[static_cast<size_t> (index)];
            const auto left = pad + numberSize + space::sm;
            const auto textW = getWidth() - left - pad;
            auto y = static_cast<float> (pad) + 18.0f + 4.0f + textHeight (str (step.body), font (type::label), static_cast<float> (textW)) + static_cast<float> (space::sm);
            int x = left;
            for (auto& b : buttons)
            {
                const auto w = juce::jmin (textW, b->getBestWidthForHeight (size::controlHeight) + space::md);
                if (x > left && x + w > left + textW)
                {
                    x = left;
                    y += static_cast<float> (size::controlHeight + space::xs);
                }
                b->setBounds (x, static_cast<int> (y), w, size::controlHeight);
                x += w + space::xs;
            }
        }

        void paint (juce::Graphics& g) override
        {
            const auto& project = owner.studio.project();
            const auto& step = guide.steps[static_cast<size_t> (index)];
            const bool done = mg::isDone (project, guide, step);
            const bool current = index == mg::currentStep (project, guide);
            auto r = getLocalBounds().toFloat().reduced (0.5f, 2.0f);

            if (open)
                drawCard (g, r, colour::accent, size::radius);
            else if (isMouseOver())
            {
                g.setColour (colour::controlHover.withAlpha (0.5f));
                g.fillRoundedRectangle (r, size::radius);
            }

            // The number, a tick when done.
            auto circle = juce::Rectangle<float> (static_cast<float> (pad), static_cast<float> (open ? pad - 2 : 10), numberSize, numberSize);
            if (done)
            {
                g.setColour (colour::success.withAlpha (0.2f));
                g.fillEllipse (circle);
                drawIcon (g, icons::check(), circle.reduced (6.0f), colour::success);
            }
            else if (open || current)
            {
                g.setColour (open ? colour::accent : colour::accentSoft);
                g.fillEllipse (circle);
                g.setColour (open ? colour::onAccent : colour::text);
                g.setFont (monoFont (type::caption));
                g.drawText (juce::String (index + 1), circle, juce::Justification::centred);
            }
            else
            {
                g.setColour (colour::lineStrong);
                g.drawEllipse (circle.reduced (0.5f), 1.0f);
                g.setColour (colour::textDim);
                g.setFont (monoFont (type::caption));
                g.drawText (juce::String (index + 1), circle, juce::Justification::centred);
            }

            const auto left = static_cast<float> (pad + numberSize + space::sm);
            auto text = r.withLeft (left).withTrimmedRight (static_cast<float> (pad));
            g.setColour (done && ! open ? colour::textDim : colour::text);
            g.setFont (font (type::body, open || current ? Weight::semibold : Weight::medium));
            const auto titleTop = open ? static_cast<float> (pad) - 2.0f : 12.0f;
            g.drawText (str (step.title), text.withTop (titleTop).withHeight (20.0f), juce::Justification::centredLeft, true);
            if (! open)
                return;

            auto body = text.withTop (static_cast<float> (pad) + 22.0f);
            const auto bodyH = textHeight (str (step.body), font (type::label), body.getWidth());
            drawWrapped (g, str (step.body), font (type::label), colour::textDim, body.withHeight (bodyH));
            if (! step.hint.empty())
            {
                const auto hintH = textHeight (str (step.hint), font (type::caption), body.getWidth());
                drawWrapped (g, str (step.hint), font (type::caption), colour::textFaint,
                             body.withTop (r.getBottom() - static_cast<float> (pad) - hintH).withHeight (hintH));
            }
        }

        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (open || e.mouseWasDraggedSinceMouseDown())
                return;
            juce::Component::SafePointer<GuidePanel> safe (&owner);
            const auto i = index;
            juce::MessageManager::callAsync ([safe, i] { if (safe != nullptr) safe->expandStep (i); });
        }

    private:
        void addButton (const juce::String& text, const juce::String& tip, std::function<void()> click)
        {
            auto b = std::make_unique<juce::TextButton> (text, tip);
            b->onClick = [safe = juce::Component::SafePointer<GuidePanel> (&owner), click = std::move (click)]
            {
                // The panel rebuilds on the edit a click makes; run after this button's own click.
                juce::MessageManager::callAsync ([safe, click] { if (safe != nullptr) click(); });
            };
            addAndMakeVisible (*b);
            buttons.push_back (std::move (b));
        }

        int buttonRows (int width) const
        {
            int rows = 1, x = 0;
            for (const auto& b : buttons)
            {
                const auto w = juce::jmin (width, b->getBestWidthForHeight (size::controlHeight) + space::md);
                if (x > 0 && x + w > width)
                {
                    ++rows;
                    x = 0;
                }
                x += w + space::xs;
            }
            return rows;
        }

        GuidePanel& owner;
        const mg::Guide& guide;
        int index;
        bool open;
        std::vector<std::unique_ptr<juce::TextButton>> buttons;
    };

    // ------------------------------------------------------------------ scrolling content
    class GuidePanel::Content final : public juce::Component
    {
    public:
        explicit Content (GuidePanel& p) : owner (p) {}

        void rebuild (int width)
        {
            cards.clear();
            rows.clear();
            const auto* g = owner.guide();
            int y = space::xs;
            if (g == nullptr)
            {
                for (const auto& guide : guides::builtIn())
                {
                    auto c = std::make_unique<GuideCard> (owner, guide);
                    const auto h = c->heightFor (width);
                    c->setBounds (0, y, width, h);
                    y += h;
                    addAndMakeVisible (*c);
                    cards.push_back (std::move (c));
                }
            }
            else
            {
                const auto& project = owner.studio.project();
                const auto open = owner.expanded >= 0 ? owner.expanded : mg::currentStep (project, *g);
                summaryHeight = static_cast<int> (textHeight (str (g->summary), font (type::label), static_cast<float> (width - pad * 2))) + space::md;
                y += summaryHeight;
                for (int i = 0; i < static_cast<int> (g->steps.size()); ++i)
                {
                    auto row = std::make_unique<StepRow> (owner, *g, i, i == open);
                    const auto h = row->heightFor (width);
                    row->setBounds (0, y, width, h);
                    y += h;
                    addAndMakeVisible (*row);
                    rows.push_back (std::move (row));
                }
            }
            setSize (width, y + space::lg);
        }

        void paint (juce::Graphics& g) override
        {
            if (const auto* guide = owner.guide(); guide != nullptr && summaryHeight > 0)
                drawWrapped (g, str (guide->summary), font (type::label), colour::textFaint,
                             juce::Rectangle<float> (static_cast<float> (pad), static_cast<float> (space::xs), static_cast<float> (getWidth() - pad * 2),
                                                     static_cast<float> (summaryHeight)));
        }

    private:
        GuidePanel& owner;
        std::vector<std::unique_ptr<GuideCard>> cards;
        std::vector<std::unique_ptr<StepRow>> rows;
        int summaryHeight = 0;
    };

    // ------------------------------------------------------------------ the panel
    GuidePanel::GuidePanel (Studio& s) : studio (s)
    {
        content = std::make_unique<Content> (*this);
        viewport.setViewedComponent (content.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);

        backButton.setFlat (true);
        backButton.onClick = [this] { showList(); };
        addChildComponent (backButton);
        closeButton.setFlat (true);
        closeButton.onClick = [this] { if (onClose) onClose(); };
        addAndMakeVisible (closeButton);
        studio.addListener (this);
    }

    GuidePanel::~GuidePanel()
    {
        studio.removeListener (this);
    }

    const model::guides::Guide* GuidePanel::guide() const
    {
        return guideId.empty() ? nullptr : guides::find (guideId);
    }

    void GuidePanel::openGuide (const std::string& id)
    {
        guideId = guides::find (id) != nullptr ? id : std::string {};
        expanded = -1;
        backButton.setVisible (! guideId.empty());
        rebuild();
        viewport.setViewPosition (0, 0);
        repaint();
    }

    void GuidePanel::showList() { openGuide ({}); }

    void GuidePanel::expandStep (int index)
    {
        expanded = index;
        const auto pos = viewport.getViewPosition();
        rebuild();
        viewport.setViewPosition (pos);
    }

    void GuidePanel::projectChanged()
    {
        // Ticks follow the song (an undo can untick a step); keep the open step where it is
        // unless the person had not picked one.
        const auto pos = viewport.getViewPosition();
        rebuild();
        viewport.setViewPosition (pos);
        repaint();
    }

    void GuidePanel::rebuild()
    {
        content->rebuild (juce::jmax (120, viewport.getWidth() - viewport.getScrollBarThickness()));
    }

    void GuidePanel::paint (juce::Graphics& g)
    {
        g.fillAll (colour::raised);
        g.setColour (colour::hairline);
        g.fillRect (0, 0, 1, getHeight());

        auto header = getLocalBounds().removeFromTop (headerHeight).reduced (pad, 0);
        if (backButton.isVisible())
            header.removeFromLeft (backButton.getWidth() + space::xs);
        else
        {
            drawIcon (g, icons::guide(), header.removeFromLeft (20).toFloat().withSizeKeepingCentre (18.0f, 18.0f), colour::accent);
            header.removeFromLeft (space::sm);
        }
        header.removeFromRight (closeButton.getWidth() + space::xs);

        juce::String title = "Guides";
        if (const auto* gd = guide())
        {
            title = str (gd->title);
            g.setColour (colour::textFaint);
            g.setFont (monoFont (type::caption));
            const auto progress = juce::String (mg::doneCount (studio.project(), *gd)) + " of " + juce::String (gd->steps.size());
            g.drawText (progress, header.removeFromRight (52), juce::Justification::centredRight);
        }
        if (currentLook().editorialHeadings)
        {
            g.setColour (colour::text);
            g.setFont (displayFont (type::title + 5.0f));
        }
        else
        {
            g.setColour (colour::text);
            g.setFont (font (type::title, Weight::semibold));
        }
        g.drawFittedText (title, header, juce::Justification::centredLeft, 2, 0.85f);

        g.setColour (colour::hairline);
        g.fillRect (0, headerHeight - 1, getWidth(), 1);
    }

    void GuidePanel::resized()
    {
        auto r = getLocalBounds();
        auto header = r.removeFromTop (headerHeight).reduced (pad - space::xs, (headerHeight - size::controlHeight) / 2);
        backButton.setBounds (header.removeFromLeft (size::controlHeight));
        closeButton.setBounds (header.removeFromRight (size::controlHeight));
        viewport.setBounds (r.withTrimmedLeft (1));
        rebuild();
    }
}
