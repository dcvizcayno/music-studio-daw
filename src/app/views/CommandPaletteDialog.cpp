#include "CommandPaletteDialog.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int searchHeaderHeight = 50;
        constexpr int footerHeight = 28;
        constexpr int itemRowHeight = 38;
        constexpr int categoryPillWidth = 104;
    }

    // =========================================================================
    class CommandPaletteDialog::ResultList final : public juce::Component
    {
    public:
        explicit ResultList (CommandPaletteDialog& o) : owner (o) {}

        int layoutHeight() const
        {
            const int rows = std::max (1, static_cast<int> (owner.matches.size()));
            return rows * itemRowHeight + space::sm;
        }

        void resetSelection()
        {
            selected = owner.matches.empty() ? -1 : 0;
            hover = -1;
            repaint();
        }

        [[nodiscard]] int selectedRow() const noexcept { return selected; }

        void moveSelection (int delta)
        {
            const int count = static_cast<int> (owner.matches.size());
            if (count <= 0)
            {
                selected = -1;
                return;
            }
            if (selected < 0)
                selected = 0;
            else if (delta == 1 || delta == -1)
                selected = (selected + delta + count) % count;
            else
                selected = std::clamp (selected + delta, 0, count - 1);

            if (auto* vp = findParentComponentOfClass<juce::Viewport>())
                scrollSelectionIntoView (*vp);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);

            if (owner.matches.empty())
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::body));
                g.drawText ("No commands match your search.",
                            getLocalBounds().withHeight (itemRowHeight * 2).reduced (space::lg, 0),
                            juce::Justification::centred, true);
                return;
            }

            const int w = getWidth();
            for (int row = 0; row < static_cast<int> (owner.matches.size()); ++row)
            {
                const auto& match = owner.matches[static_cast<std::size_t> (row)];
                const auto& item = owner.allItems[match.itemIndex];
                const auto rowArea = juce::Rectangle<int> (space::sm, space::xs + row * itemRowHeight,
                                                           w - space::sm * 2, itemRowHeight - 2);
                const bool isSel = (row == selected);
                const bool isHov = (row == hover);

                if (isSel)
                {
                    g.setColour (colour::accentSoft);
                    g.fillRoundedRectangle (rowArea.toFloat(), size::radiusSmall);
                    g.setColour (colour::accent);
                    g.fillRoundedRectangle (rowArea.toFloat().removeFromLeft (3.0f).reduced (0.0f, 3.0f), 1.5f);
                    g.drawRoundedRectangle (rowArea.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
                }
                else if (isHov)
                {
                    g.setColour (colour::controlHover);
                    g.fillRoundedRectangle (rowArea.toFloat(), size::radiusSmall);
                }

                auto content = rowArea.reduced (space::md, 0);

                // Category badge on the left
                const auto catBox = content.removeFromLeft (categoryPillWidth).withSizeKeepingCentre (categoryPillWidth, 20);
                g.setColour (colour::control);
                g.fillRoundedRectangle (catBox.toFloat(), size::radiusSmall);
                g.setColour (colour::line);
                g.drawRoundedRectangle (catBox.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
                g.setColour (colour::textDim);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText (item.category, catBox.reduced (space::xs, 0), juce::Justification::centred, true);

                content.removeFromLeft (space::md);

                // Active shortcut badge on the right (JetBrains Mono caption)
                if (item.shortcut.isNotEmpty())
                {
                    const auto badgeFont = monoFont (type::caption);
                    const int textW = static_cast<int> (std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, item.shortcut)));
                    const int pillW = std::max (28, textW + space::md);
                    const auto keyBox = content.removeFromRight (pillW).withSizeKeepingCentre (pillW, 22);
                    g.setColour (colour::control);
                    g.fillRoundedRectangle (keyBox.toFloat(), size::radiusSmall);
                    g.setColour (isSel ? colour::accent : colour::line);
                    g.drawRoundedRectangle (keyBox.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
                    g.setColour (colour::text);
                    g.setFont (badgeFont);
                    g.drawText (item.shortcut, keyBox, juce::Justification::centred, true);
                    content.removeFromRight (space::sm);
                }

                // Command title with matched fuzzy characters highlighted in accent colour
                drawHighlightedTitle (g, content, item.title, match.matchedTitleIndices, isSel);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int r = rowAt (e.y);
            if (r != hover)
            {
                hover = r;
                repaint();
            }
            setMouseCursor (r >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hover != -1)
            {
                hover = -1;
                repaint();
            }
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const int r = rowAt (e.y);
            if (r >= 0 && r < static_cast<int> (owner.matches.size()))
                owner.executeIndex (r);
        }

    private:
        static void drawHighlightedTitle (juce::Graphics& g, juce::Rectangle<int> area,
                                          const juce::String& title, const std::vector<int>& matchedIndices,
                                          bool isSelected)
        {
            const auto baseFont = font (type::body, isSelected ? Weight::semibold : Weight::medium);
            if (matchedIndices.empty())
            {
                g.setColour (colour::text);
                g.setFont (baseFont);
                g.drawText (title, area, juce::Justification::centredLeft, true);
                return;
            }

            std::set<int> hitSet (matchedIndices.begin(), matchedIndices.end());
            juce::AttributedString attr;
            attr.setJustification (juce::Justification::centredLeft);
            attr.setWordWrap (juce::AttributedString::none);

            const auto hiFont = font (type::body, Weight::semibold);
            const int len = title.length();
            int runStart = 0;
            while (runStart < len)
            {
                const bool hit = hitSet.count (runStart) > 0;
                int runEnd = runStart + 1;
                while (runEnd < len && (hitSet.count (runEnd) > 0) == hit)
                    ++runEnd;
                attr.append (title.substring (runStart, runEnd), hit ? hiFont : baseFont,
                             hit ? colour::accent : colour::text);
                runStart = runEnd;
            }

            juce::TextLayout layout;
            layout.createLayout (attr, static_cast<float> (std::max (1, area.getWidth())));
            layout.draw (g, area.toFloat());
        }

        int rowAt (int y) const
        {
            if (y < space::xs)
                return -1;
            const int r = (y - space::xs) / itemRowHeight;
            return (r >= 0 && r < static_cast<int> (owner.matches.size())) ? r : -1;
        }

        void scrollSelectionIntoView (juce::Viewport& vp) const
        {
            if (selected < 0)
                return;
            const int top = space::xs + selected * itemRowHeight;
            const int bottom = top + itemRowHeight;
            auto viewPos = vp.getViewPosition();
            if (top < viewPos.y)
                viewPos.y = std::max (0, top - space::xs);
            else if (bottom > viewPos.y + vp.getMaximumVisibleHeight())
                viewPos.y = bottom + space::xs - vp.getMaximumVisibleHeight();
            vp.setViewPosition (viewPos);
        }

        CommandPaletteDialog& owner;
        int selected = -1;
        int hover = -1;
    };

    // =========================================================================
    bool CommandPaletteDialog::SearchKeyHandler::keyPressed (const juce::KeyPress& key, juce::Component*)
    {
        if (key == juce::KeyPress::upKey)
        {
            owner.list->moveSelection (-1);
            return true;
        }
        if (key == juce::KeyPress::downKey)
        {
            owner.list->moveSelection (1);
            return true;
        }
        if (key == juce::KeyPress::pageUpKey)
        {
            owner.list->moveSelection (-8);
            return true;
        }
        if (key == juce::KeyPress::pageDownKey)
        {
            owner.list->moveSelection (8);
            return true;
        }
        if (key == juce::KeyPress::returnKey)
        {
            owner.executeSelected();
            return true;
        }
        if (key == juce::KeyPress::escapeKey)
        {
            owner.close();
            return true;
        }
        // Pressing Ctrl+K / Cmd+K while already open dismisses the palette cleanly.
        if (key == juce::KeyPress ('k', juce::ModifierKeys::commandModifier, 0))
        {
            owner.close();
            return true;
        }
        return false;
    }

    // =========================================================================
    CommandPaletteDialog::CommandPaletteDialog()
    {
        setWantsKeyboardFocus (true);

        list = std::make_unique<ResultList> (*this);
        viewport.setViewedComponent (list.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (8);
        addAndMakeVisible (viewport);

        search.setTextToShowWhenEmpty ("Type a command, view, or shortcut...", colour::textFaint);
        search.setFont (font (type::body));
        search.setIndents (32, 9);
        search.setTitle ("Command Palette search");
        search.onTextChange = [this] { updateFilter(); };
        search.onReturnKey = [this] { executeSelected(); };
        search.onEscapeKey = [this] { close(); };
        search.addKeyListener (&keyHandler);
        addAndMakeVisible (search);
    }

    CommandPaletteDialog::~CommandPaletteDialog()
    {
        search.removeKeyListener (&keyHandler);
        viewport.setViewedComponent (nullptr, false);
    }

    void CommandPaletteDialog::open (std::vector<keys::PaletteItem> items)
    {
        allItems = std::move (items);
        if (auto* parent = getParentComponent())
            setBounds (parent->getLocalBounds());

        search.clear();
        updateFilter();
        viewport.setViewPosition (0, 0);
        setVisible (true);
        toFront (false);
        search.grabKeyboardFocus();
    }

    void CommandPaletteDialog::close()
    {
        setVisible (false);
        if (auto* parent = getParentComponent())
            parent->grabKeyboardFocus();
    }

    void CommandPaletteDialog::updateFilter()
    {
        matches = keys::filterPaletteItems (allItems, search.getText());
        list->resetSelection();
        viewport.setViewPosition (0, 0);
        resized();
        repaint();
    }

    void CommandPaletteDialog::executeSelected()
    {
        executeIndex (list->selectedRow());
    }

    void CommandPaletteDialog::executeIndex (int matchRow)
    {
        if (matchRow < 0 || matchRow >= static_cast<int> (matches.size()))
            return;
        const auto chosen = allItems[matches[static_cast<std::size_t> (matchRow)].itemIndex];
        close();
        if (onExecute)
            onExecute (chosen);
    }

    juce::Rectangle<int> CommandPaletteDialog::cardBounds() const
    {
        const int w = std::max (340, std::min (660, getWidth() - space::xxl * 2));
        const int h = std::max (240, std::min (480, getHeight() - space::xxl * 2));
        const int x = (getWidth() - w) / 2;
        const int y = std::max (space::xl, std::min (getHeight() - h - space::xl, (getHeight() - h) / 4));
        return { x, y, w, h };
    }

    void CommandPaletteDialog::paint (juce::Graphics& g)
    {
        g.setColour (colour::canvas.withAlpha (0.72f));
        g.fillAll();

        const auto card = cardBounds();
        g.setColour (colour::panel);
        g.fillRoundedRectangle (card.toFloat(), size::radius);
        g.setColour (colour::lineStrong);
        g.drawRoundedRectangle (card.toFloat().reduced (0.5f), size::radius, 1.0f);

        // Divider below search input
        g.setColour (colour::hairline);
        g.fillRect (card.getX() + 1, card.getY() + searchHeaderHeight, card.getWidth() - 2, 1);

        // Footer bar
        auto footer = card.withTop (card.getBottom() - footerHeight);
        g.setColour (colour::raised);
        g.fillRoundedRectangle (footer.toFloat().reduced (1.0f, 1.0f), size::radiusSmall);
        g.setColour (colour::hairline);
        g.fillRect (card.getX() + 1, footer.getY(), card.getWidth() - 2, 1);

        auto footerInner = footer.reduced (space::md, 0);
        const juce::String countText = search.getText().trim().isEmpty()
            ? juce::String (static_cast<int> (allItems.size())) + " commands"
            : juce::String (static_cast<int> (matches.size())) + " of " + juce::String (static_cast<int> (allItems.size())) + " matches";
        g.setColour (colour::textFaint);
        g.setFont (monoFont (type::caption));
        g.drawText (countText, footerInner, juce::Justification::centredLeft, true);

        g.setFont (font (type::caption));
        g.drawText ("Up/Down navigate   Enter run   Esc close", footerInner, juce::Justification::centredRight, true);
    }

    void CommandPaletteDialog::paintOverChildren (juce::Graphics& g)
    {
        const auto iconBox = search.getBounds().removeFromLeft (30).toFloat().withSizeKeepingCentre (15.0f, 15.0f);
        drawIcon (g, icons::search(), iconBox, colour::accent);
    }

    void CommandPaletteDialog::resized()
    {
        auto card = cardBounds();
        auto header = card.removeFromTop (searchHeaderHeight);
        search.setBounds (header.reduced (space::md, space::sm));
        card.removeFromBottom (footerHeight);
        viewport.setBounds (card.reduced (1, 1));
        const int listW = std::max (100, viewport.getMaximumVisibleWidth());
        list->setSize (listW, std::max (viewport.getHeight(), list->layoutHeight()));
    }

    void CommandPaletteDialog::mouseDown (const juce::MouseEvent& e)
    {
        if (! cardBounds().contains (e.getPosition()))
            close();
    }

    bool CommandPaletteDialog::keyPressed (const juce::KeyPress& key)
    {
        if (key == juce::KeyPress::escapeKey)
        {
            close();
            return true;
        }
        if (key == juce::KeyPress::upKey)
        {
            list->moveSelection (-1);
            return true;
        }
        if (key == juce::KeyPress::downKey)
        {
            list->moveSelection (1);
            return true;
        }
        if (key == juce::KeyPress::returnKey)
        {
            executeSelected();
            return true;
        }
        return true;   // modal while open: keys do not leak to the window behind
    }
}
