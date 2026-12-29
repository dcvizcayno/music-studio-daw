#pragma once

#include "../Theme.h"

#include <algorithm>
#include <cmath>
#include <cstring>

/** Tooltip cards (ADR-0223): a bold title, wrapped instructions and a pointer at the mouse.
    Views keep writing plain `setTooltip` text; the title comes from the control's own name. Header only,
    because the look and feel is compiled into many small test programs. */
namespace ms::ui::tooltip
{
    /** For a component whose title depends on where the mouse is (a tab, a mixer channel). */
    struct Titled
    {
        virtual ~Titled() = default;
        /** The title for what is under the mouse now; empty falls back to the usual rules. */
        virtual juce::String getTooltipTitle() = 0;
    };

    struct Text
    {
        juce::String title, body;
        bool operator== (const Text&) const = default;
    };

    /** Between title and body, inside the tooltip window and in tips that bring their own title, such as
        a row of a list (join). Tips may contain line breaks. */
    inline constexpr juce::juce_wchar marker = 0x1f;

    [[nodiscard]] inline juce::String join (const Text& t) { return t.title.isEmpty() ? t.body : t.title + juce::String::charToString (marker) + t.body; }
    [[nodiscard]] inline Text split (const juce::String& joined)
    {
        const auto at = joined.indexOfChar (marker);
        return at < 0 ? Text { {}, joined } : Text { joined.substring (0, at), joined.substring (at + 1) };
    }

    [[nodiscard]] inline juce::String capitalised (const juce::String& s)
    {
        return s.isEmpty() ? s : s.substring (0, 1).toUpperCase() + s.substring (1);
    }

    /** What is left of `tip` once it no longer has to say `title`; the whole tip when it does not start with it. */
    [[nodiscard]] inline juce::String without (const juce::String& tip, const juce::String& title)
    {
        if (! tip.startsWithIgnoreCase (title))
            return tip;
        auto rest = tip.substring (title.length());
        if (rest.trim().isEmpty() || rest.trim() == ".")
            return {};
        if (rest.startsWith (" ("))
        {
            // "Solo (Ctrl-click: only this one). More." reads "Ctrl-click: only this one. More."
            int depth = 0, close = -1;
            for (int i = 1; i < rest.length() && close < 0; ++i)
            {
                if (rest[i] == '(') ++depth;
                if (rest[i] == ')' && --depth == 0) close = i;
            }
            if (close < 0)
                return tip;
            const auto after = rest.substring (close + 1).trimStart();
            const auto inside = rest.substring (2, close);
            if (after.isNotEmpty() && ! juce::String (".,:;").containsChar (after[0]))
                return tip;   // the brackets are part of a sentence
            // "Smart tool (1): move, trim" reads "Move, trim (1)"
            if (after.startsWithChar (':'))
                return capitalised (after.substring (1).trim()) + " (" + inside + ")";
            return capitalised (inside + after);
        }
        for (const auto* gap : { ": ", ". ", " - ", " | " })
            if (rest.startsWith (gap))
                return capitalised (rest.substring (static_cast<int> (std::strlen (gap))).trim());
        return tip;
    }

    /** The short name a tip opens with ("Mute" in "Mute. Right-click: solo"), or nothing. */
    [[nodiscard]] inline juce::String leadingName (const juce::String& tip)
    {
        int end = -1;
        for (const auto* gap : { ": ", ". ", " - ", " | ", " (" })
            if (const auto at = tip.indexOf (gap); at > 0 && (end < 0 || at < end))
                end = at;
        const auto name = (end < 0 ? tip.trimCharactersAtEnd (".") : tip.substring (0, end)).trim();
        const auto words = juce::StringArray::fromTokens (name, " ", {}).size();
        if (name.length() > 34 || words > 6 || name.containsAnyOf ("\n,;"))
            return {};
        if (end >= 0 && without (tip, name) == tip)
            return {};   // brackets in the middle of a sentence
        // "Drag (Shift fine)" and "Click to select (Ctrl adds)" are instructions, not names.
        const auto first = name.upToFirstOccurrenceOf (" ", false, false).toLowerCase();
        if (end >= 0 && (first == "click" || first == "drag" || first == "double-click" || first == "right-click" || first == "hover" || first == "press"))
            return {};
        return name;
    }

    /** Title and body for a control's tip: the control's own name first, then the name its tip opens with. */
    [[nodiscard]] inline Text describe (juce::Component& c, const juce::String& tip)
    {
        if (tip.isEmpty())
            return {};
        if (tip.containsChar (marker))
            return split (tip);   // it came from join, title included
        const auto usable = [&tip] (const juce::String& s)
        { return s.length() > 2 && s.length() <= 48 && ! s.containsChar ('\n') && s.containsAnyOf ("abcdefghijklmnopqrstuvwxyz") && (s != tip || s.length() <= 34); };
        const auto make = [&tip] (const juce::String& title) { return Text { capitalised (title), without (tip, title) }; };

        if (auto* titled = dynamic_cast<Titled*> (&c))
            if (const auto t = titled->getTooltipTitle(); t.isNotEmpty())
                return make (t);
        if (const auto t = c.getTitle().trim(); usable (t))
            return make (t);
        if (const auto t = leadingName (tip); t.isNotEmpty())
            return make (t);
        if (auto* b = dynamic_cast<juce::Button*> (&c))
            if (const auto t = b->getButtonText().trim(); usable (t))
                return make (t);
        if (const auto t = c.getName().trim(); usable (t))
            return make (t);
        return { {}, tip };
    }

    /** Where the card goes and where its pointer sits, in the parent's coordinates. */
    struct Placement
    {
        juce::Rectangle<int> bounds;   ///< with room for the shadow and the pointer
        float pointerX = 0.0f;         ///< from the left of `bounds`
        bool below = false;            ///< the card is under the mouse, so the pointer is on top
    };

    inline constexpr int shadow = 12, pointer = 7, padX = 14, padY = 12, titleGap = 4, maxTextWidth = 290;

    /** One layout for measuring and drawing, so text can never be cut off. */
    struct Layout
    {
        juce::TextLayout title, body;
        int width = 0, height = 0;

        Layout (const Text& t, juce::Colour ink, int maxWidth)
        {
            const auto lay = [&] (juce::TextLayout& l, const juce::String& s, const juce::Font& f)
            {
                if (s.isEmpty())
                    return;
                juce::AttributedString a;
                a.setWordWrap (juce::AttributedString::byWord);
                a.setLineSpacing (2.0f);
                a.append (s, f, ink);
                l.createLayout (a, static_cast<float> (maxWidth));
                for (const auto& line : l)
                    width = std::max (width, static_cast<int> (std::ceil (line.getLineBoundsX().getEnd())) + 1);
                height += static_cast<int> (std::ceil (l.getHeight()));
            };
            lay (title, t.title, font (type::body + 1.0f, Weight::semibold));
            lay (body, t.body, font (type::body));
            if (t.title.isNotEmpty() && t.body.isNotEmpty())
                height += titleGap;
        }
    };

    [[nodiscard]] inline Placement place (const Text& text, juce::Point<int> mouse, juce::Rectangle<int> parent)
    {
        const auto widest = juce::jlimit (60, maxTextWidth, parent.getWidth() - 2 * (padX + 4));
        const Layout l (text, juce::Colours::black, widest);
        const auto w = l.width + 2 * padX, h = l.height + 2 * padY;

        Placement p;
        const auto above = mouse.y - 6 - pointer - h;
        const auto under = mouse.y + 20 + pointer;   // clear of the mouse pointer itself
        p.below = above < parent.getY() + 4 && parent.getBottom() - under - h > above - parent.getY();
        const auto x = juce::jlimit (parent.getX() + 4, std::max (parent.getX() + 4, parent.getRight() - 4 - w), mouse.x - w / 2);
        const auto y = juce::jlimit (parent.getY() + 4, std::max (parent.getY() + 4, parent.getBottom() - 4 - h), p.below ? under : above);
        p.bounds = { x - shadow, y - shadow, w + 2 * shadow, h + 2 * shadow };
        const auto edge = static_cast<float> (shadow + pointer) + size::radius + 4.0f;
        const auto right = static_cast<float> (p.bounds.getWidth()) - edge;
        p.pointerX = right > edge ? juce::jlimit (edge, right, static_cast<float> (mouse.x - p.bounds.getX())) : static_cast<float> (p.bounds.getWidth()) * 0.5f;
        return p;
    }

    /** A light card in every look: dark looks swap their text and canvas colours, light looks use `raised`. */
    inline void draw (juce::Graphics& g, const Text& text, int w, int h, float pointerX, bool below)
    {
        const bool darkLook = colour::text.getPerceivedBrightness() > colour::canvas.getPerceivedBrightness();
        const auto paper = darkLook ? colour::text : colour::raised;
        const auto ink = darkLook ? colour::canvas : colour::text;

        const auto card = juce::Rectangle<int> (w, h).reduced (shadow).toFloat();
        const auto radius = juce::jlimit (4.0f, 12.0f, size::radius + 2.0f);
        const auto base = below ? card.getY() + 1.0f : card.getBottom() - 1.0f;
        const auto tip = below ? card.getY() - static_cast<float> (pointer) : card.getBottom() + static_cast<float> (pointer);
        juce::Path arrow;
        arrow.addTriangle (pointerX - static_cast<float> (pointer) - 1.0f, base, pointerX + static_cast<float> (pointer) + 1.0f, base, pointerX, tip);
        juce::Path shape;
        shape.addRoundedRectangle (card, radius);
        shape.addPath (arrow);

        juce::DropShadow (juce::Colours::black.withAlpha (darkLook ? 0.45f : 0.22f), shadow - 3, { 0, 2 }).drawForPath (g, shape);
        if (! darkLook)
        {
            g.setColour (colour::lineStrong);
            g.strokePath (shape, juce::PathStrokeType (1.5f));
        }
        g.setColour (paper);
        g.fillPath (shape);

        const Layout l (text, ink, w - 2 * (shadow + padX));
        auto area = card.reduced (static_cast<float> (padX), static_cast<float> (padY));
        if (text.title.isNotEmpty())
        {
            l.title.draw (g, area.withHeight (l.title.getHeight()));
            area.removeFromTop (std::ceil (l.title.getHeight()) + static_cast<float> (titleGap));
        }
        if (text.body.isNotEmpty())
            l.body.draw (g, area.withHeight (l.body.getHeight()));
    }

    /** The app's tooltip window: adds the titles, and lets the mouse through so a card never blocks a control. */
    class Window final : public juce::TooltipWindow
    {
    public:
        explicit Window (juce::Component* parent, int delayMs = 600) : juce::TooltipWindow (parent, delayMs)
        {
            setOpaque (false);
            setInterceptsMouseClicks (false, false);
        }

        juce::String getTipFor (juce::Component& c) override
        {
            const auto tip = juce::TooltipWindow::getTipFor (c);
            if (tip.isEmpty())
                return tip;
            shareWindowWith (c);
            return join (describe (c, tip));
        }

        /** A call-out (the Add effect list) sits beside our parent, in front of it. Its cards would open
            behind it, so move up to the window they share, where a card can come to the front. */
        void shareWindowWith (juce::Component& c)
        {
            auto* parent = getParentComponent();
            if (parent == nullptr || parent == &c || parent->isParentOf (&c))
                return;
            if (auto* top = c.getTopLevelComponent(); top != parent && top->isParentOf (parent))
                top->addChildComponent (this);
        }
    };
}
