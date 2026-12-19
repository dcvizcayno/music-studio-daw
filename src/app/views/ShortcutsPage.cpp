#include "ShortcutsPage.h"

#include "../Theme.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int padX = 24;
        constexpr int padTop = 20;
        constexpr int rowHeight = 40;
        constexpr int listHeight = 380;
    }

    // =========================================================================
    class ShortcutsPage::ShortcutRowComponent final : public juce::Component
    {
    public:
        explicit ShortcutRowComponent (ShortcutsPage& o) : owner (o)
        {
            addAndMakeVisible (rebindBtn);
            addAndMakeVisible (resetBtn);
            rebindBtn.onClick = [this]
            {
                if (isCapturingThis)
                    owner.cancelCapture();
                else
                    owner.beginCapture (item.scope, item.action, item.title);
            };
            resetBtn.onClick = [this] { owner.resetSingle (item.scope, item.action); };
        }

        void update (const RowItem& newItem, bool capturingNow, bool selectedNow)
        {
            item = newItem;
            isCapturingThis = capturingNow;
            isSelected = selectedNow;

            rebindBtn.setButtonText (isCapturingThis ? "Press key..." : "Rebind...");
            rebindBtn.setTooltip (isCapturingThis
                ? "Press the new shortcut chord now, or press Esc to cancel"
                : "Capture a new keyboard shortcut for " + item.title);
            resetBtn.setEnabled (item.overridden);
            resetBtn.setTooltip (item.overridden
                ? "Reset to layout default (" + (item.defaultKey.isEmpty() ? juce::String ("Unbound") : item.defaultKey) + ")"
                : "Already using layout default");
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds();
            if (isCapturingThis)
            {
                g.fillAll (colour::accentSoft);
                g.setColour (colour::accent);
                g.fillRect (0, 0, 3, b.getHeight());
            }
            else if (isSelected)
            {
                g.fillAll (colour::controlHover.withAlpha (0.55f));
            }
            else
            {
                g.fillAll (colour::canvas);
            }

            g.setColour (colour::hairline);
            g.fillRect (space::sm, b.getHeight() - 1, b.getWidth() - space::sm * 2, 1);

            auto area = b.reduced (space::md, 4);
            area.removeFromRight (166);   // reserve space for Rebind + Reset buttons

            // Active shortcut badge
            const auto keyBadge = area.removeFromRight (136).withSizeKeepingCentre (130, 24);
            const juce::String shownKey = isCapturingThis ? juce::String ("Press a key...")
                                        : item.activeKey.isNotEmpty() ? item.activeKey
                                                                      : juce::String ("Unbound");
            g.setColour (isCapturingThis ? colour::accent.withAlpha (0.20f)
                         : item.overridden ? colour::accentSoft
                                           : colour::control);
            g.fillRoundedRectangle (keyBadge.toFloat(), size::radiusSmall);
            g.setColour (isCapturingThis || item.overridden ? colour::accent : colour::line);
            g.drawRoundedRectangle (keyBadge.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
            g.setColour (item.activeKey.isEmpty() && ! isCapturingThis ? colour::textFaint : colour::text);
            g.setFont (monoFont (type::caption));
            g.drawText (shownKey, keyBadge.reduced (6, 0), juce::Justification::centred, true);

            area.removeFromRight (space::sm);

            // Action title + category/scope subtitle
            g.setColour (colour::text);
            g.setFont (font (type::label, item.overridden ? Weight::semibold : Weight::medium));
            g.drawText (item.title, area.removeFromTop (18), juce::Justification::centredLeft, true);

            juce::String meta = item.category + "  |  " + item.scopeLabel;
            if (item.overridden)
                meta << "  |  Custom (default: " << (item.defaultKey.isEmpty() ? juce::String ("None") : item.defaultKey) << ")";
            g.setColour (item.overridden ? colour::accent : colour::textDim);
            g.setFont (font (type::caption));
            g.drawText (meta, area, juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (space::md, 6);
            auto controls = r.removeFromRight (158);
            resetBtn.setBounds (controls.removeFromRight (64));
            controls.removeFromRight (space::xs);
            rebindBtn.setBounds (controls);
        }

    private:
        ShortcutsPage& owner;
        RowItem item;
        bool isCapturingThis = false;
        bool isSelected = false;
        juce::TextButton rebindBtn { "Rebind..." };
        juce::TextButton resetBtn { "Reset" };
    };

    // =========================================================================
    class ShortcutsPage::ShortcutListModel final : public juce::ListBoxModel
    {
    public:
        explicit ShortcutListModel (ShortcutsPage& o) : owner (o) {}

        int getNumRows() override
        {
            return static_cast<int> (owner.filteredRows.size());
        }

        void paintListBoxItem (int, juce::Graphics& g, int, int, bool) override
        {
            g.fillAll (colour::canvas);
        }

        juce::Component* refreshComponentForRow (int rowNumber, bool isRowSelected, juce::Component* existing) override
        {
            if (rowNumber < 0 || rowNumber >= static_cast<int> (owner.filteredRows.size()))
            {
                delete existing;
                return nullptr;
            }
            auto* rowComp = dynamic_cast<ShortcutRowComponent*> (existing);
            if (rowComp == nullptr)
            {
                delete existing;
                rowComp = new ShortcutRowComponent (owner);
            }
            const auto& r = owner.filteredRows[static_cast<std::size_t> (rowNumber)];
            const bool cap = owner.capturing.has_value()
                             && owner.capturing->scope == r.scope
                             && owner.capturing->action == r.action;
            rowComp->update (r, cap, isRowSelected);
            return rowComp;
        }

        juce::String getNameForRow (int rowNumber) override
        {
            if (rowNumber >= 0 && rowNumber < static_cast<int> (owner.filteredRows.size()))
                return owner.filteredRows[static_cast<std::size_t> (rowNumber)].title;
            return {};
        }

    private:
        ShortcutsPage& owner;
    };

    // =========================================================================
    ShortcutsPage::ShortcutsPage (Studio& s, juce::File file, std::function<void()> onChanged)
        : studio (s), overridesFile (std::move (file)), shortcutsChanged (std::move (onChanged))
    {
        setWantsKeyboardFocus (true);

        layoutBox.addItem (keys::layoutName (keys::Layout::fl), 1);
        layoutBox.addItem (keys::layoutName (keys::Layout::classic), 2);
        layoutBox.setTitle ("Base keyboard layout");
        layoutBox.onChange = [this]
        {
            if (suppressLayoutChange)
                return;
            const auto next = layoutBox.getSelectedId() == 2 ? keys::Layout::classic : keys::Layout::fl;
            studio.setKeyLayout (next);
            cancelCapture();
            refresh();
            if (shortcutsChanged)
                shortcutsChanged();
        };
        addAndMakeVisible (layoutBox);

        filterBox.setTextToShowWhenEmpty ("Filter actions, categories, or shortcuts...", colour::textFaint);
        filterBox.setFont (font (type::body));
        filterBox.setTitle ("Filter shortcuts");
        filterBox.onTextChange = [this] { rebuildRows(); };
        addAndMakeVisible (filterBox);

        scopeBox.addItem ("All scopes", 1);
        scopeBox.addItem (keys::scopeName (keys::Scope::global), 2);
        scopeBox.addItem (keys::scopeName (keys::Scope::pianoRoll), 3);
        scopeBox.addItem (keys::scopeName (keys::Scope::arrangement), 4);
        scopeBox.addItem (keys::scopeName (keys::Scope::rack), 5);
        scopeBox.addItem (keys::scopeName (keys::Scope::browser), 6);
        scopeBox.addItem (keys::scopeName (keys::Scope::mixer), 7);
        scopeBox.addItem (keys::scopeName (keys::Scope::routing), 8);
        scopeBox.setSelectedId (1, juce::dontSendNotification);
        scopeBox.setTitle ("Filter by scope");
        scopeBox.onChange = [this] { rebuildRows(); };
        addAndMakeVisible (scopeBox);

        resetAllBtn.setTooltip ("Clear all custom keyboard shortcut overrides and restore the active layout defaults");
        resetAllBtn.onClick = [this] { resetAll(); };
        addAndMakeVisible (resetAllBtn);

        assignConflictBtn.onClick = [this]
        {
            if (pendingConflict)
                commitOverride (pendingConflict->scope, pendingConflict->action, pendingConflict->candidateKey);
        };
        cancelCaptureBtn.onClick = [this] { cancelCapture(); };
        addChildComponent (assignConflictBtn);
        addChildComponent (cancelCaptureBtn);

        listModel = std::make_unique<ShortcutListModel> (*this);
        listBox.setModel (listModel.get());
        listBox.setRowHeight (rowHeight);
        listBox.setColour (juce::ListBox::backgroundColourId, colour::canvas);
        listBox.setColour (juce::ListBox::outlineColourId, colour::hairline);
        listBox.setOutlineThickness (1);
        listBox.setTitle ("Keyboard shortcuts list");
        addAndMakeVisible (listBox);

        refresh();
    }

    ShortcutsPage::~ShortcutsPage()
    {
        listBox.setModel (nullptr);
    }

    void ShortcutsPage::refresh()
    {
        suppressLayoutChange = true;
        layoutBox.setSelectedId (studio.keyLayout() == keys::Layout::classic ? 2 : 1, juce::dontSendNotification);
        suppressLayoutChange = false;
        rebuildRows();
        syncButtons();
        if (onNeedsLayout)
            onNeedsLayout();
    }

    void ShortcutsPage::rebuildRows()
    {
        const auto layout = studio.keyLayout();
        const auto query = filterBox.getText().trim().toLowerCase();
        const int scopeFilterId = scopeBox.getSelectedId();

        filteredRows.clear();
        for (const auto& info : keys::catalog())
        {
            if (scopeFilterId >= 2)
            {
                const auto wantedScope = static_cast<keys::Scope> (scopeFilterId - 2);
                if (info.scope != wantedScope)
                    continue;
            }

            RowItem r;
            r.scope = info.scope;
            r.action = info.action;
            r.category = info.category;
            r.scopeLabel = keys::scopeName (info.scope);
            r.title = info.title;
            r.activeKey = keys::keyFor (layout, info.scope, info.action);
            r.defaultKey = keys::defaultKeyFor (layout, info.scope, info.action);
            r.overridden = keys::hasOverride (info.scope, info.action);

            if (query.isNotEmpty())
            {
                const juce::String haystack = (r.title + " " + r.category + " " + r.scopeLabel + " " + r.activeKey + " " + r.defaultKey).toLowerCase();
                juce::StringArray tokens;
                tokens.addTokens (query, " \t", {});
                tokens.removeEmptyStrings();
                bool ok = true;
                for (const auto& t : tokens)
                {
                    if (! haystack.contains (t))
                    {
                        ok = false;
                        break;
                    }
                }
                if (! ok)
                    continue;
            }
            filteredRows.push_back (std::move (r));
        }

        listBox.updateContent();
        listBox.repaint();
        repaint();
    }

    void ShortcutsPage::beginCapture (keys::Scope scope, keys::Action action, const juce::String& title)
    {
        capturing = CaptureState { scope, action, title };
        pendingConflict.reset();
        syncButtons();
        listBox.updateContent();
        listBox.repaint();
        grabKeyboardFocus();
        if (onNeedsLayout)
            onNeedsLayout();
        repaint();
    }

    void ShortcutsPage::cancelCapture()
    {
        capturing.reset();
        pendingConflict.reset();
        syncButtons();
        listBox.updateContent();
        listBox.repaint();
        if (onNeedsLayout)
            onNeedsLayout();
        repaint();
    }

    void ShortcutsPage::commitOverride (keys::Scope scope, keys::Action action, const juce::KeyPress& key)
    {
        keys::setOverride (scope, action, key);
        capturing.reset();
        pendingConflict.reset();
        persistAndNotify();
        refresh();
    }

    void ShortcutsPage::resetSingle (keys::Scope scope, keys::Action action)
    {
        if (! keys::hasOverride (scope, action))
            return;
        keys::clearOverride (scope, action);
        if (capturing && capturing->scope == scope && capturing->action == action)
            capturing.reset();
        pendingConflict.reset();
        persistAndNotify();
        refresh();
    }

    void ShortcutsPage::resetAll()
    {
        if (keys::overrideCount() == 0)
            return;
        keys::resetAllOverrides();
        capturing.reset();
        pendingConflict.reset();
        persistAndNotify();
        refresh();
    }

    void ShortcutsPage::persistAndNotify()
    {
        if (overridesFile != juce::File())
            (void) keys::saveOverrides (overridesFile);
        if (shortcutsChanged)
            shortcutsChanged();
    }

    void ShortcutsPage::syncButtons()
    {
        const auto count = keys::overrideCount();
        resetAllBtn.setEnabled (count > 0);
        resetAllBtn.setButtonText (count > 0
            ? "Reset All to Defaults (" + juce::String (static_cast<int> (count)) + ")"
            : "Reset All to Defaults");

        const bool showBanner = capturing.has_value() || pendingConflict.has_value();
        assignConflictBtn.setVisible (pendingConflict.has_value());
        cancelCaptureBtn.setVisible (showBanner);
    }

    bool ShortcutsPage::keyPressed (const juce::KeyPress& key)
    {
        if (! capturing)
            return false;

        if (key == juce::KeyPress::escapeKey)
        {
            cancelCapture();
            return true;
        }

        const auto norm = keys::normalizeKey (key);
        if (! norm.isValid())
            return true;

        if (const auto conflict = keys::detectConflict (studio.keyLayout(), capturing->scope, capturing->action, norm))
        {
            pendingConflict = PendingConflict { capturing->scope, capturing->action, capturing->title, norm, *conflict };
            syncButtons();
            if (onNeedsLayout)
                onNeedsLayout();
            repaint();
            return true;
        }

        commitOverride (capturing->scope, capturing->action, norm);
        return true;
    }

    int ShortcutsPage::layout (int width)
    {
        const int inner = std::max (360, width - padX * 2);
        int y = padTop;

        // Title + subtitle
        y += 32 + 22 + space::md;

        // Top controls row 1: Base layout + Reset All
        const int layoutW = std::min (260, inner / 2);
        layoutBox.setBounds (padX + 96, y, layoutW, size::controlHeight);
        resetAllBtn.setBounds (padX + inner - 196, y, 196, size::controlHeight);
        y += size::controlHeight + space::sm;

        // Top controls row 2: Filter box + Scope dropdown
        const int scopeW = 160;
        filterBox.setBounds (padX, y, std::max (140, inner - scopeW - space::sm), size::controlHeight);
        scopeBox.setBounds (padX + inner - scopeW, y, scopeW, size::controlHeight);
        y += size::controlHeight + space::md;

        // Optional live capture / conflict warning banner
        const bool showBanner = capturing.has_value() || pendingConflict.has_value();
        if (showBanner)
        {
            const int bannerH = pendingConflict.has_value() ? 58 : 44;
            bannerBounds = { padX, y, inner, bannerH };
            auto btnArea = bannerBounds.reduced (space::md, (bannerH - size::controlHeight) / 2);
            cancelCaptureBtn.setBounds (btnArea.removeFromRight (76));
            if (pendingConflict.has_value())
            {
                btnArea.removeFromRight (space::xs);
                assignConflictBtn.setBounds (btnArea.removeFromRight (118));
            }
            y += bannerH + space::sm;
        }
        else
        {
            bannerBounds = {};
        }

        // Shortcuts list
        listBox.setBounds (padX, y, inner, listHeight);
        y += listHeight + space::md;

        cachedHeight = y + padTop;
        return cachedHeight;
    }

    void ShortcutsPage::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const int inner = std::max (360, getWidth() - padX * 2);

        const auto editorial = currentLook().editorialHeadings;
        g.setColour (colour::text);
        g.setFont (editorial ? displayFont (type::display + 8.0f) : font (type::display, Weight::semibold));
        g.drawText ("Shortcuts", padX, padTop, inner, 32, juce::Justification::centredLeft, true);

        g.setColour (colour::textDim);
        g.setFont (font (type::body));
        g.drawText ("Customize any keyboard shortcut on top of your base layout. Changes save automatically to shortcuts.json.",
                    padX, padTop + 32, inner, 20, juce::Justification::centredLeft, true);

        // Label for Base layout selector
        const int row1Y = padTop + 32 + 22 + space::md;
        g.setColour (colour::textDim);
        g.setFont (font (type::body, Weight::medium));
        g.drawText ("Base layout", padX, row1Y, 90, size::controlHeight, juce::Justification::centredLeft, true);

        // Live capture / conflict warning banner
        if (! bannerBounds.isEmpty())
        {
            const bool isConflict = pendingConflict.has_value();
            const auto tint = isConflict ? colour::warning : colour::accent;
            g.setColour (tint.withAlpha (0.14f));
            g.fillRoundedRectangle (bannerBounds.toFloat(), size::radiusSmall);
            g.setColour (tint);
            g.fillRoundedRectangle (bannerBounds.toFloat().removeFromLeft (4.0f), 2.0f);
            g.drawRoundedRectangle (bannerBounds.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);

            auto textArea = bannerBounds.reduced (space::md, space::xs).withTrimmedLeft (4);
            textArea.removeFromRight (isConflict ? 210 : 88);

            g.setColour (colour::text);
            if (isConflict)
            {
                g.setFont (font (type::label, Weight::semibold));
                const juce::String headline = "Shortcut conflict: " + keys::formatKey (pendingConflict->candidateKey)
                    + " is already bound to \"" + pendingConflict->conflict.actionTitle + "\" ("
                    + keys::scopeName (pendingConflict->conflict.scope) + ").";
                g.drawText (headline, textArea.removeFromTop (22), juce::Justification::centredLeft, true);
                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
                g.drawText ("Click Assign Anyway to bind \"" + pendingConflict->targetTitle
                            + "\" to this chord, or press a different key.",
                            textArea, juce::Justification::centredLeft, true);
            }
            else if (capturing)
            {
                g.setFont (font (type::label, Weight::semibold));
                g.drawText ("Listening for new shortcut for \"" + capturing->title + "\" ("
                            + keys::scopeName (capturing->scope) + ")...",
                            textArea.removeFromTop (20), juce::Justification::centredLeft, true);
                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
                g.drawText ("Press any key combination now, or press Esc to cancel.",
                            textArea, juce::Justification::centredLeft, true);
            }
        }

        // Summary count below list
        const int footerY = listBox.getBottom() + space::xs;
        g.setColour (colour::textFaint);
        g.setFont (monoFont (type::caption));
        const juce::String summary = juce::String (static_cast<int> (filteredRows.size())) + " actions shown   |   "
            + juce::String (static_cast<int> (keys::overrideCount())) + " custom override(s) active";
        g.drawText (summary, padX, footerY, inner, 18, juce::Justification::centredLeft, true);
    }

    void ShortcutsPage::resized()
    {
        if (getWidth() > 0)
            layout (getWidth());
    }
}
