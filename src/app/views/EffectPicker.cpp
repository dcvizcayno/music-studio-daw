#include "EffectPicker.h"

#include "../ItemTips.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int normalPad = 12;
        constexpr int compactPad = 6;
        constexpr int normalGap = space::sm;
        constexpr int compactGap = 4;
        constexpr int normalHeaderH = size::controlHeight;
        constexpr int compactHeaderH = 26;
        constexpr int normalFooterH = 34;
        constexpr int compactFooterH = 28;
        constexpr int emptyAreaNormalH = 48;
        constexpr int emptyAreaCompactH = 36;
        constexpr int edgeMargin = 6;
        constexpr int minPreferredSideWidth = 240;
        constexpr int minPopupWidth = 176;
        constexpr int defaultArrowSize = 16;

        int chromeHeight (bool compact) noexcept
        {
            const int pad = compact ? compactPad : normalPad;
            const int gap = compact ? compactGap : normalGap;
            const int headerH = compact ? compactHeaderH : normalHeaderH;
            const int footerH = compact ? compactFooterH : normalFooterH;
            // Top pad + search + gap + [list] + gap + divider(1) + gap/2 + footer + bottom pad
            return pad * 2 + headerH + gap * 2 + 1 + footerH;
        }

        int minContentHeightFor (bool compact) noexcept
        {
            const int rowH = compact ? EffectPicker::compactRowHeight : EffectPicker::normalRowHeight;
            return chromeHeight (compact) + rowH;
        }

        int desiredContentHeightFor (int itemCount, bool compact) noexcept
        {
            const int rowH = compact ? EffectPicker::compactRowHeight : EffectPicker::normalRowHeight;
            const int emptyH = compact ? emptyAreaCompactH : emptyAreaNormalH;
            const int cappedRows = std::min (std::max (0, itemCount), 200);
            const int listH = itemCount <= 0 ? emptyH : cappedRows * rowH;
            return chromeHeight (compact) + listH;
        }

        juce::String builtInKey (dsp::EffectType t)
        {
            return "builtin:" + juce::String (dsp::toString (t));
        }

        juce::String pluginKey (const engine::PluginEntry& e)
        {
            return "plugin:" + engine::normalizePluginPathKey (e.path) + "|" + e.stableId;
        }

        double currentScaleFor (const juce::Component* comp) noexcept
        {
            if (comp != nullptr)
            {
                if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (comp->getScreenBounds()))
                    return display->scale;
            }
            return juce::Desktop::getInstance().getGlobalScaleFactor();
        }
    }

    // =========================================================================
    std::vector<dsp::EffectType> EffectPicker::matching (const juce::String& query)
    {
        const auto words = juce::StringArray::fromTokens (query.trim().toLowerCase(), " ", "");
        std::vector<dsp::EffectType> starts, contains;
        for (const auto t : dsp::allEffectTypes)
        {
            const auto name = juce::String (dsp::displayName (t)).toLowerCase();
            auto text = name + " " + juce::String (dsp::toString (t)).toLowerCase() + " " + juce::String (dsp::describe (t)).toLowerCase();
            if (t == dsp::EffectType::mrLovendor)
                text += " di harmonic bass low end color enhancer";
            else if (t == dsp::EffectType::mrAir)
                text += " treble bright brighten high end exciter enhancer sparkle sheen vocal master";
            else if (t == dsp::EffectType::mrClarAir)
                text += " treble bright brighten high end shelf shelving parallel eq mid side air clarity vocal master";
            bool all = true;
            for (const auto& w : words)
                all = all && (w.isEmpty() || text.contains (w));
            if (! all)
                continue;
            (words.size() > 0 && name.startsWith (words[0]) ? starts : contains).push_back (t);
        }
        starts.insert (starts.end(), contains.begin(), contains.end());
        return starts;
    }

    EffectPicker::PopupLayout EffectPicker::computePopupLayout (juce::Rectangle<int> hostBounds,
                                                                juce::Rectangle<int> anchorInHost,
                                                                int itemCount,
                                                                int callOutBorder,
                                                                int arrowSize) noexcept
    {
        PopupLayout out;
        out.effectiveAnchorInHost = anchorInHost;

        const int border = std::max (0, callOutBorder);
        const int arrow = std::max (0, arrowSize);
        const int hostW = std::max (1, hostBounds.getWidth());
        const int hostH = std::max (1, hostBounds.getHeight());

        // Maximum content width/height that can ever fit inside hostBounds with CallOutBox borders.
        const int tightMaxW = std::max (120, hostW - border * 2);
        const int paddedMaxW = hostW - border * 2 - edgeMargin * 2;
        const int maxContentW = paddedMaxW >= minPopupWidth ? paddedMaxW : tightMaxW;
        const int clampedPrefW = std::clamp (preferredWidth, std::min (minPopupWidth, maxContentW), maxContentW);

        const int tightMaxH = std::max (64, hostH - border * 2);
        const int paddedMaxH = hostH - border * 2 - edgeMargin * 2;
        const int fullHostH = paddedMaxH >= minContentHeightFor (true) ? paddedMaxH : tightMaxH;

        // Normal maximum height: smaller of 600 logical units and 70% of host height.
        const int cap70 = static_cast<int> (std::floor (static_cast<double> (hostH) * 0.70));
        const int heightCap = std::max (std::min (minContentHeightFor (true), fullHostH),
                                        std::min (normalMaxHeight, cap70));

        // Clamp anchor inside host so off-edge anchors still produce sensible side budgets.
        const auto safeAnchor = anchorInHost.getIntersection (hostBounds);
        const auto refAnchor = safeAnchor.isEmpty() ? anchorInHost.constrainedWithin (hostBounds) : safeAnchor;
        out.effectiveAnchorInHost = refAnchor;

        // Usable content space on each of the 4 sides around refAnchor (accounting for border + arrow + edgeMargin).
        const int sideOverhead = border + arrow + edgeMargin;
        const int availAbove = refAnchor.getY() - hostBounds.getY() - sideOverhead;
        const int availBelow = hostBounds.getBottom() - refAnchor.getBottom() - sideOverhead;
        const int availLeft  = refAnchor.getX() - hostBounds.getX() - sideOverhead;
        const int availRight = hostBounds.getRight() - refAnchor.getRight() - sideOverhead;

        const int bestVertAvail = std::max (availAbove, availBelow);
        const int bestHorizAvail = std::max (availLeft, availRight);
        const int minSideW = std::min (clampedPrefW, minPreferredSideWidth);

        const int normalMinH = minContentHeightFor (false);
        const int compactMinH = minContentHeightFor (true);
        const int desiredNormalH = desiredContentHeightFor (itemCount, false);
        const int desiredCompactH = desiredContentHeightFor (itemCount, true);

        const bool narrowHost = clampedPrefW < minPreferredSideWidth;
        const bool horizCanFitNormal = bestHorizAvail >= minSideW && fullHostH >= normalMinH;
        const bool vertCanFitNormal = bestVertAvail >= normalMinH && ! narrowHost;

        auto chooseNormalSize = [&] (int chosenW, int heightBudget)
        {
            out.compact = false;
            out.rowHeight = normalRowHeight;
            out.contentWidth = chosenW;
            const int maxH = std::max (normalMinH, std::min (heightCap, heightBudget));
            out.contentHeight = std::clamp (desiredNormalH, std::min (desiredNormalH, maxH), maxH);
            out.contentHeight = std::max (std::min (normalMinH, maxH), out.contentHeight);
        };

        if (vertCanFitNormal && horizCanFitNormal)
        {
            const int vertCap = std::min (heightCap, bestVertAvail);
            const int horizCap = std::min (heightCap, fullHostH);
            // Prefer the side that gives more usable height; break ties toward vertical when both fit desiredNormalH.
            if (horizCap > vertCap && desiredNormalH > vertCap)
                chooseNormalSize (std::min (clampedPrefW, bestHorizAvail), horizCap);
            else
                chooseNormalSize (clampedPrefW, vertCap);
        }
        else if (vertCanFitNormal)
        {
            chooseNormalSize (clampedPrefW, std::min (heightCap, bestVertAvail));
        }
        else if (horizCanFitNormal)
        {
            chooseNormalSize (std::min (clampedPrefW, bestHorizAvail), std::min (heightCap, fullHostH));
        }
        else
        {
            // Compact layout fallback when neither side fits normal header + 1 row + footer (e.g. small FloatingStrip).
            out.compact = true;
            out.rowHeight = compactRowHeight;
            const int compactMaxW = clampedPrefW;
            const bool vertFitsCompact = bestVertAvail >= compactMinH;
            const bool horizFitsCompact = bestHorizAvail >= std::min (compactMaxW, minPopupWidth) && fullHostH >= compactMinH;

            if (vertFitsCompact && (! horizFitsCompact || bestVertAvail >= fullHostH))
            {
                out.contentWidth = compactMaxW;
                const int maxH = std::max (compactMinH, std::min (heightCap, bestVertAvail));
                out.contentHeight = std::clamp (desiredCompactH, std::min (desiredCompactH, maxH), maxH);
            }
            else if (horizFitsCompact)
            {
                out.contentWidth = std::min (compactMaxW, bestHorizAvail);
                const int maxH = std::max (compactMinH, std::min (heightCap, fullHostH));
                out.contentHeight = std::clamp (desiredCompactH, std::min (desiredCompactH, maxH), maxH);
            }
            else
            {
                // Neither side around the anchor fits even compact header + 1 row + footer:
                // reposition within the host (overlapping anchor if unavoidable on a tiny window).
                out.repositionedWithinHost = true;
                out.contentWidth = compactMaxW;
                const int maxH = std::max (std::min (compactMinH, fullHostH),
                                           std::min (std::max (heightCap, compactMinH), fullHostH));
                out.contentHeight = std::clamp (desiredCompactH, std::min (desiredCompactH, maxH), maxH);
                out.effectiveAnchorInHost = hostBounds.withSizeKeepingCentre (1, 1);
            }
        }

        // Final hard clamp to ensure CallOutBox + borders NEVER exceed hostBounds.
        out.contentWidth = std::clamp (out.contentWidth, std::min (120, tightMaxW), tightMaxW);
        out.contentHeight = std::clamp (out.contentHeight, std::min (64, tightMaxH), tightMaxH);
        return out;
    }

    // =========================================================================
    EffectPicker::EffectPicker (std::function<void (Choice)> pickCallback, const engine::PluginCatalog* plugins,
                                const engine::PluginPolicy* policy)
        : onPick (std::move (pickCallback)), catalog (plugins), pluginPolicy (policy)
    {
        setFocusContainerType (FocusContainerType::focusContainer);
        setWantsKeyboardFocus (false);

        search.setTitle ("Search effects");
        search.setTextToShowWhenEmpty ("Search effects", colour::textFaint);
        search.setFont (font (type::body));
        search.setIndents (10, 7);
        search.setTabKeyUsedAsCharacter (false);
        search.setExplicitFocusOrder (1);
        search.onTextChange = [this] { refilter(); };
        search.onReturnKey = [this] { activateSelection(); };
        search.addKeyListener (this);
        addAndMakeVisible (search);

        list.setTitle ("Effects list");
        list.setModel (this);
        list.setRowHeight (normalRowHeight);
        list.setMultipleSelectionEnabled (false);
        list.setClickingTogglesRowSelection (false);
        list.setOutlineThickness (0);
        list.setWantsKeyboardFocus (true);
        list.setExplicitFocusOrder (2);
        list.addKeyListener (this);
        list.addMouseListener (&hoverTracker, true);
        if (auto* vp = list.getViewport())
        {
            vp->setScrollBarsShown (true, false, true, false);
            vp->setScrollBarThickness (10);
        }
        addAndMakeVisible (list);

        fileButton.setTitle ("Plugin file...");
        fileButton.setTooltip ("Browse for a VST3, CLAP, AU or LV2 file");
        fileButton.setWantsKeyboardFocus (true);
        fileButton.setExplicitFocusOrder (3);
        fileButton.onClick = [this] { activateFileButton(); };
        fileButton.addKeyListener (this);
        addAndMakeVisible (fileButton);

        lookAndFeelChanged();
        refilter();

        // Sensible standalone default size before open() / attachHost() constrains to the top-level host.
        const auto desiredH = std::min (normalMaxHeight, desiredContentHeightFor (resultCount(), false));
        setSize (preferredWidth, std::max (minContentHeightFor (false), desiredH));
    }

    EffectPicker::~EffectPicker()
    {
        if (hostSafe != nullptr)
            hostSafe->removeComponentListener (this);
        search.removeKeyListener (this);
        list.removeKeyListener (this);
        list.removeMouseListener (&hoverTracker);
        fileButton.removeKeyListener (this);
        list.setModel (nullptr);
    }

    void EffectPicker::open (juce::Component& anchor, juce::Rectangle<int> areaInAnchor, std::function<void (Choice)> onPick,
                             const engine::PluginCatalog* plugins, const engine::PluginPolicy* policy)
    {
        auto* top = anchor.getTopLevelComponent();
        if (top == nullptr)
            return;

        auto picker = std::make_unique<EffectPicker> (std::move (onPick), plugins, policy);
        auto* raw = picker.get();
        const auto areaInTop = top->getLocalArea (&anchor, areaInAnchor);

        // Compute initial bounded dimensions BEFORE launching the CallOutBox so JUCE places it cleanly on the best side.
        const auto initial = computePopupLayout (top->getLocalBounds(), areaInTop, raw->resultCount());
        raw->applyCompactState (initial.compact);
        raw->setSize (initial.contentWidth, initial.contentHeight);

        auto& box = juce::CallOutBox::launchAsynchronously (std::move (picker), initial.effectiveAnchorInHost, top);
        raw->attachHost (top, &anchor, areaInAnchor);

        if (initial.repositionedWithinHost)
        {
            box.setArrowSize (0.0f);
            box.updatePosition (initial.effectiveAnchorInHost, top->getLocalBounds());
            box.setBounds (box.getBounds().constrainedWithin (top->getLocalBounds()));
        }

        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<EffectPicker> (raw)]
        {
            if (safe != nullptr && safe->isShowing())
                safe->search.grabKeyboardFocus();
        });
    }

    void EffectPicker::attachHost (juce::Component* host, juce::Component* anchor, juce::Rectangle<int> areaInAnchor)
    {
        if (hostSafe != nullptr)
            hostSafe->removeComponentListener (this);

        hostSafe = host;
        anchorSafe = anchor;
        anchorAreaInAnchor = areaInAnchor;
        if (hostSafe != nullptr)
        {
            hostSafe->addComponentListener (this);
            lastDesktopScale = currentScaleFor (hostSafe.getComponent());
            if (anchorSafe != nullptr)
                lastAnchorInHost = hostSafe->getLocalArea (anchorSafe.getComponent(), anchorAreaInAnchor);
            else
                lastAnchorInHost = anchorAreaInAnchor;
        }
        recalculateLayout();
    }

    void EffectPicker::recalculateLayout()
    {
        if (updatingLayout || hostSafe == nullptr)
            return;

        updatingLayout = true;
        const auto hostBounds = hostSafe->getLocalBounds();
        if (anchorSafe != nullptr && hostSafe->isParentOf (anchorSafe.getComponent()))
            lastAnchorInHost = hostSafe->getLocalArea (anchorSafe.getComponent(), anchorAreaInAnchor);
        else if (anchorSafe != nullptr && anchorSafe.getComponent() == hostSafe.getComponent())
            lastAnchorInHost = anchorAreaInAnchor;

        auto* box = findParentComponentOfClass<juce::CallOutBox>();
        int border = 20;
        if (box != nullptr)
            border = std::max (box->getLookAndFeel().getCallOutBoxBorderSize (*box), defaultArrowSize);

        const auto layout = computePopupLayout (hostBounds, lastAnchorInHost, resultCount(), border, defaultArrowSize);
        applyCompactState (layout.compact);
        if (getWidth() != layout.contentWidth || getHeight() != layout.contentHeight)
            setSize (layout.contentWidth, layout.contentHeight);

        if (box != nullptr)
        {
            box->setArrowSize (layout.repositionedWithinHost ? 0.0f : static_cast<float> (defaultArrowSize));
            box->updatePosition (layout.effectiveAnchorInHost, hostBounds);
            if (layout.repositionedWithinHost || ! hostBounds.contains (box->getBounds()))
                box->setBounds (box->getBounds().constrainedWithin (hostBounds));
        }

        if (selected >= 0 && selected < resultCount())
            list.scrollToEnsureRowIsOnscreen (selected);
        else if (auto* vp = list.getViewport())
            vp->setViewPosition (0, 0);

        updatingLayout = false;
    }

    void EffectPicker::applyCompactState (bool useCompact)
    {
        if (compact == useCompact)
            return;
        compact = useCompact;
        search.setFont (font (compact ? type::label : type::body));
        search.setIndents (compact ? 7 : 10, compact ? 4 : 7);
        list.setRowHeight (currentRowHeight());
        resized();
        repaint();
    }

    void EffectPicker::setQuery (const juce::String& query)
    {
        search.setText (query, false);
        refilter();
    }

    void EffectPicker::scrollToRow (int row)
    {
        if (row < 0 || row >= resultCount())
            return;
        list.scrollToEnsureRowIsOnscreen (row);
    }

    bool EffectPicker::activateSelection()
    {
        if (done || items.empty() || selected < 0 || selected >= resultCount())
            return false;
        pickItem (selected);
        return true;
    }

    bool EffectPicker::activateFileButton()
    {
        if (done)
            return false;
        fireChoice (Choice {});
        return true;
    }

    void EffectPicker::dismissWithoutPicking()
    {
        if (done)
            return;
        done = true;
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
    }

    const EffectPicker::Item* EffectPicker::itemAt (int row) const noexcept
    {
        if (row < 0 || row >= resultCount())
            return nullptr;
        return &items[static_cast<size_t> (row)];
    }

    bool EffectPicker::isScrollableOverflow() const noexcept
    {
        return resultCount() * currentRowHeight() > list.getHeight();
    }

    // =========================================================================
    void EffectPicker::refilter()
    {
        const juce::String previousKey = (selected >= 0 && selected < resultCount())
                                             ? items[static_cast<size_t> (selected)].stableKey
                                             : juce::String();

        items.clear();
        const auto query = search.getText();

        for (const auto t : matching (query))
        {
            Item item;
            item.builtIn = t;
            item.stableKey = builtInKey (t);
            items.push_back (std::move (item));
        }

        if (catalog != nullptr)
        {
            const auto found = catalog->search (query, false);
            for (const auto* e : found)
            {
                if (e == nullptr)
                    continue;
                if (pluginPolicy != nullptr && ! pluginPolicy->isVisibleInPickers (e->path, e->stableId))
                    continue;
                Item item;
                item.plugin = *e;
                item.stableKey = pluginKey (*e);
                items.push_back (std::move (item));
            }
        }

        hover = -1;
        list.updateContent();

        int nextSelected = -1;
        if (! items.empty())
        {
            nextSelected = 0;
            if (previousKey.isNotEmpty())
            {
                for (int i = 0; i < resultCount(); ++i)
                {
                    if (items[static_cast<size_t> (i)].stableKey == previousKey)
                    {
                        nextSelected = i;
                        break;
                    }
                }
            }
        }

        updatingSelection = true;
        selected = nextSelected;
        if (selected >= 0)
            list.selectRow (selected, false, true);
        else
            list.deselectAllRows();
        updatingSelection = false;

        if (hostSafe != nullptr)
            recalculateLayout();

        if (auto* vp = list.getViewport())
        {
            const int maxScrollY = std::max (0, resultCount() * currentRowHeight() - vp->getMaximumVisibleHeight());
            if (vp->getViewPositionY() > maxScrollY)
                vp->setViewPosition (0, maxScrollY);
        }

        if (selected >= 0)
            list.scrollToEnsureRowIsOnscreen (selected);
        else if (auto* vp = list.getViewport())
            vp->setViewPosition (0, 0);

        list.repaint();
        repaint();
    }

    int EffectPicker::visibleRowStep() const noexcept
    {
        const int rh = std::max (1, currentRowHeight());
        return std::max (1, list.getHeight() / rh);
    }

    void EffectPicker::selectRowAndReveal (int row)
    {
        if (items.empty())
        {
            selected = -1;
            updatingSelection = true;
            list.deselectAllRows();
            updatingSelection = false;
            return;
        }
        const int clamped = std::clamp (row, 0, resultCount() - 1);
        updatingSelection = true;
        selected = clamped;
        list.selectRow (selected, false, true);
        updatingSelection = false;
        list.scrollToEnsureRowIsOnscreen (selected);
        list.repaint();
    }

    void EffectPicker::moveSelectionBy (int delta)
    {
        if (items.empty())
            return;
        const int base = selected < 0 ? 0 : selected;
        selectRowAndReveal (base + delta);
    }

    void EffectPicker::pickItem (int row)
    {
        if (done || row < 0 || row >= resultCount())
            return;
        const auto& item = items[static_cast<size_t> (row)];
        Choice c;
        if (item.builtIn)
            c.builtIn = *item.builtIn;
        else
            c.pluginPath = item.plugin.path;
        fireChoice (std::move (c));
    }

    void EffectPicker::fireChoice (Choice c)
    {
        if (done)
            return;
        done = true;
        auto callback = onPick;
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
        if (callback)
        {
            if (invokeAsync)
                juce::MessageManager::callAsync ([callback = std::move (callback), c = std::move (c)] { callback (c); });
            else
                callback (c);
        }
    }

    // ========================================================================= juce::ListBoxModel
    int EffectPicker::getNumRows()
    {
        return resultCount();
    }

    void EffectPicker::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool rowIsSelected)
    {
        if (row < 0 || row >= resultCount())
            return;

        auto r = juce::Rectangle<int> (0, 0, w, h);
        const bool isSelected = rowIsSelected || row == selected;
        const bool isHovered = row == hover && ! isSelected;

        if (isSelected)
        {
            g.setColour (colour::accentSoft);
            g.fillRoundedRectangle (r.reduced (0, 1).toFloat(), size::radiusSmall);
            if (list.hasKeyboardFocus (true))
            {
                g.setColour (colour::accent);
                g.drawRoundedRectangle (r.reduced (0, 1).toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
            }
        }
        else if (isHovered)
        {
            g.setColour (colour::controlHover);
            g.fillRoundedRectangle (r.reduced (0, 1).toFloat(), size::radiusSmall);
        }

        const int insetX = compact ? space::xs + 2 : space::sm;
        const int insetY = compact ? 2 : 4;
        auto textArea = r.reduced (insetX, insetY);
        const int titleH = compact ? 15 : 17;

        const auto& item = items[static_cast<size_t> (row)];
        g.setColour (colour::text);
        g.setFont (font (compact ? type::label : type::body, Weight::medium));
        g.drawText (item.displayTitle(), textArea.removeFromTop (titleH), juce::Justification::centredLeft, true);

        g.setColour (colour::textDim);
        g.setFont (font (type::caption));
        if (item.builtIn)
        {
            g.drawText (dsp::describe (*item.builtIn), textArea, juce::Justification::centredLeft, true);
        }
        else
        {
            const auto& e = item.plugin;
            const auto sub = (e.vendor.isNotEmpty() ? e.vendor + juce::String::fromUTF8 (" \xc2\xb7 ") : juce::String())
                             + e.format + " plugin";
            g.drawText (sub, textArea, juce::Justification::centredLeft, true);
        }
    }

    juce::String EffectPicker::getTooltipForRow (int row)
    {
        const auto* item = itemAt (row);
        return item != nullptr && item->builtIn ? itemtips::tooltipText (itemtips::forEffect (*item->builtIn)) : juce::String();
    }

    void EffectPicker::selectedRowsChanged (int lastRowSelected)
    {
        if (updatingSelection)
            return;
        if (lastRowSelected >= 0 && lastRowSelected < resultCount())
            selected = lastRowSelected;
        else if (items.empty())
            selected = -1;
        // Strict separation of selection vs. activation: never insert an effect here.
        list.repaint();
    }

    void EffectPicker::listBoxItemClicked (int row, const juce::MouseEvent& e)
    {
        if (e.mods.isPopupMenu() || row < 0 || row >= resultCount())
            return;
        selectRowAndReveal (row);
        pickItem (row);
    }

    void EffectPicker::returnKeyPressed (int lastRowSelected)
    {
        if (items.empty())
            return;
        const int target = (lastRowSelected >= 0 && lastRowSelected < resultCount()) ? lastRowSelected : selected;
        if (target >= 0 && target < resultCount())
            pickItem (target);
    }

    // ========================================================================= juce::KeyListener
    bool EffectPicker::keyPressed (const juce::KeyPress& key, juce::Component* originatingComponent)
    {
        return handleKey (key, originatingComponent);
    }

    bool EffectPicker::handleKey (const juce::KeyPress& key, juce::Component* originatingComponent)
    {
        if (key == juce::KeyPress::escapeKey)
        {
            dismissWithoutPicking();
            return true;
        }

        // Explicit Tab / Shift+Tab cycle: search -> list (when non-empty) -> Plugin file... -> search.
        if (key.isKeyCode (juce::KeyPress::tabKey))
        {
            const bool backwards = key.getModifiers().isShiftDown();
            if (originatingComponent == &search)
            {
                if (backwards)
                    fileButton.grabKeyboardFocus();
                else if (! items.empty())
                    list.grabKeyboardFocus();
                else
                    fileButton.grabKeyboardFocus();
                return true;
            }
            if (originatingComponent == &list || list.isParentOf (originatingComponent))
            {
                if (backwards)
                    search.grabKeyboardFocus();
                else
                    fileButton.grabKeyboardFocus();
                return true;
            }
            if (originatingComponent == &fileButton)
            {
                if (backwards && ! items.empty())
                    list.grabKeyboardFocus();
                else
                    search.grabKeyboardFocus();
                return true;
            }
        }

        if (originatingComponent == &search)
        {
            if (key == juce::KeyPress::downKey)     { moveSelectionBy (1); return true; }
            if (key == juce::KeyPress::upKey)       { moveSelectionBy (-1); return true; }
            if (key == juce::KeyPress::pageDownKey) { moveSelectionBy (visibleRowStep()); return true; }
            if (key == juce::KeyPress::pageUpKey)   { moveSelectionBy (-visibleRowStep()); return true; }
            // Preserve Home, End, Left, Right, Backspace, Delete, Ctrl+A/C/V/X for TextEditor editing.
            return false;
        }

        if (originatingComponent == &list || list.isParentOf (originatingComponent))
        {
            if (key == juce::KeyPress::downKey)     { moveSelectionBy (1); return true; }
            if (key == juce::KeyPress::upKey)       { moveSelectionBy (-1); return true; }
            if (key == juce::KeyPress::pageDownKey) { moveSelectionBy (visibleRowStep()); return true; }
            if (key == juce::KeyPress::pageUpKey)   { moveSelectionBy (-visibleRowStep()); return true; }
            if (key == juce::KeyPress::homeKey)     { selectRowAndReveal (0); return true; }
            if (key == juce::KeyPress::endKey)      { selectRowAndReveal (resultCount() - 1); return true; }
            if (key == juce::KeyPress::returnKey)
            {
                activateSelection();
                return true;
            }
            return false;
        }

        if (originatingComponent == &fileButton)
        {
            if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
            {
                activateFileButton();
                return true;
            }
        }

        return false;
    }

    // ========================================================================= Hover tracking
    void EffectPicker::HoverTracker::mouseMove (const juce::MouseEvent& e)
    {
        owner.updateHoverFromMouse (e);
    }

    void EffectPicker::HoverTracker::mouseExit (const juce::MouseEvent&)
    {
        if (owner.hover != -1)
        {
            owner.hover = -1;
            owner.list.repaint();
        }
    }

    void EffectPicker::updateHoverFromMouse (const juce::MouseEvent& e)
    {
        const auto posInList = e.getEventRelativeTo (&list).getPosition();
        int nextHover = -1;
        if (list.getLocalBounds().contains (posInList))
        {
            const int r = list.getRowContainingPosition (posInList.x, posInList.y);
            if (r >= 0 && r < resultCount())
                nextHover = r;
        }
        if (nextHover != hover)
        {
            hover = nextHover;
            list.repaint();
        }
    }

    // ========================================================================= Host lifecycle & scaling
    void EffectPicker::componentMovedOrResized (juce::Component& comp, bool, bool wasResized)
    {
        if (&comp != hostSafe.getComponent())
            return;
        const double scale = currentScaleFor (hostSafe.getComponent());
        const bool scaleChanged = std::abs (scale - lastDesktopScale) > 1.0e-3;
        lastDesktopScale = scale;
        if (wasResized || scaleChanged)
            recalculateLayout();
    }

    void EffectPicker::componentBeingDeleted (juce::Component& comp)
    {
        if (&comp == hostSafe.getComponent())
        {
            comp.removeComponentListener (this);
            hostSafe = nullptr;
            anchorSafe = nullptr;
            dismissWithoutPicking();
        }
    }

    void EffectPicker::parentHierarchyChanged()
    {
        const double scale = currentScaleFor (this);
        if (std::abs (scale - lastDesktopScale) > 1.0e-3)
        {
            lastDesktopScale = scale;
            recalculateLayout();
        }
    }

    void EffectPicker::lookAndFeelChanged()
    {
        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
        list.setColour (juce::ListBox::textColourId, colour::text);
        fileButton.setColour (juce::TextButton::buttonColourId, colour::control);
        fileButton.setColour (juce::TextButton::textColourOffId, colour::text);
        repaint();
    }

    // ========================================================================= Layout & painting
    void EffectPicker::resized()
    {
        const int pad = currentPad();
        const int gap = currentGap();
        const int headerH = currentHeaderHeight();
        const int footerH = currentFooterHeight();

        auto area = getLocalBounds().reduced (pad);
        search.setBounds (area.removeFromTop (headerH));
        area.removeFromTop (gap);

        auto footer = area.removeFromBottom (footerH);
        fileButton.setBounds (footer);
        area.removeFromBottom (gap + 1);   // gap + 1 px hairline above footer

        const auto listBounds = area.getHeight() > 0 ? area : juce::Rectangle<int> (area.getX(), area.getY(), area.getWidth(), 0);
        list.setBounds (listBounds);
        emptyStateBounds = listBounds;

        if (selected >= 0 && selected < resultCount())
            list.scrollToEnsureRowIsOnscreen (selected);
    }

    void EffectPicker::paint (juce::Graphics& g)
    {
        g.setColour (colour::raised);
        g.fillRoundedRectangle (getLocalBounds().toFloat(),
                                findParentComponentOfClass<juce::CallOutBox>() == nullptr ? size::radius : size::radiusSmall);

        // Hairline separating scrollable results from pinned Plugin file... footer.
        const int pad = currentPad();
        const int dividerY = fileButton.getY() - std::max (1, currentGap() / 2) - 1;
        g.setColour (colour::hairline);
        g.fillRect (pad, dividerY, std::max (0, getWidth() - pad * 2), 1);

        if (items.empty() && ! emptyStateBounds.isEmpty())
        {
            auto r = emptyStateBounds.reduced (space::sm, 4);
            g.setColour (colour::textDim);
            g.setFont (font (compact ? type::label : type::body, Weight::medium));
            if (r.getHeight() >= 38)
            {
                auto top = r.withSizeKeepingCentre (r.getWidth(), 34);
                g.drawText ("No effects found", top.removeFromTop (18), juce::Justification::centred, true);
                g.setColour (colour::textFaint);
                g.setFont (font (type::caption));
                g.drawText ("Try another search, or choose Plugin file... below", top, juce::Justification::centred, true);
            }
            else
            {
                g.drawText ("No effects found", r, juce::Justification::centred, true);
            }
        }
    }
}
