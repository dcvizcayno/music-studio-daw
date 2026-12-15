#include "ThirdPartyPluginsPage.h"

#include "../Theme.h"

#include <algorithm>
#include <set>

namespace ms::app
{
    using namespace ui;

    namespace
    {
        constexpr int padX = 24;
        constexpr int padTop = 18;
        constexpr int rowHeight = 40;

        juce::Colour statusColour (const juce::String& key)
        {
            if (key == "ready")       return colour::success;
            if (key == "quarantined") return colour::danger;
            if (key == "failed")      return colour::danger;
            if (key == "disabled")    return colour::warning;
            if (key == "missing")     return colour::warning;
            if (key == "hidden")      return colour::textDim;
            return colour::textFaint;
        }

        void drawStatusPill (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& label, const juce::String& key)
        {
            const auto c = statusColour (key);
            g.setColour (c.withAlpha (0.16f));
            g.fillRoundedRectangle (area.toFloat(), 10.0f);
            g.setColour (c.withAlpha (0.55f));
            g.drawRoundedRectangle (area.toFloat().reduced (0.5f), 10.0f, 1.0f);
            g.setColour (c);
            g.setFont (font (type::caption - 0.5f, Weight::semibold));
            g.drawText (label, area.reduced (6, 0), juce::Justification::centred, true);
        }

        juce::File appProgramFolder()
        {
            return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        }
    }

    // =========================================================================
    class ThirdPartyPluginsPage::PluginListComponent final : public juce::Component,
                                                             private juce::ListBoxModel
    {
    public:
        explicit PluginListComponent (ThirdPartyPluginsPage& o) : owner (o)
        {
            list.setModel (this);
            list.setRowHeight (rowHeight);
            list.setTitle ("Third-party plugins");
            addAndMakeVisible (list);
            lookAndFeelChanged();
        }

        void sync()
        {
            list.updateContent();
            int sel = -1;
            for (int i = 0; i < static_cast<int> (owner.filteredRows.size()); ++i)
                if (engine::normalizePluginPathKey (owner.filteredRows[static_cast<size_t> (i)].path) == owner.selectedPathKey)
                {
                    sel = i;
                    break;
                }
            if (sel >= 0)
                list.selectRow (sel, false, false);
            else
                list.deselectAllRows();
            list.repaint();
        }

        void lookAndFeelChanged() override
        {
            list.setColour (juce::ListBox::backgroundColourId, colour::canvas);
            list.setColour (juce::ListBox::outlineColourId, colour::hairline);
            list.setOutlineThickness (1);
        }

        void resized() override { list.setBounds (getLocalBounds()); }

    private:
        int getNumRows() override { return std::max (1, static_cast<int> (owner.filteredRows.size())); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            g.fillAll (selected && ! owner.filteredRows.empty() ? colour::accentSoft : colour::canvas);
            if (owner.filteredRows.empty())
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::label));
                g.drawText ("No third-party plugins match these filters. Press Scan new & changed to discover installed VST3, CLAP, AU or LV2 plugins.",
                            12, 0, w - 24, h, juce::Justification::centredLeft, true);
                return;
            }
            if (! juce::isPositiveAndBelow (row, static_cast<int> (owner.filteredRows.size())))
                return;

            const auto& r = owner.filteredRows[static_cast<size_t> (row)];
            g.setColour (colour::hairline);
            g.fillRect (8, h - 1, w - 16, 1);

            auto box = juce::Rectangle<int> (8, 4, w - 16, h - 8);
            const auto starBox = box.removeFromLeft (24).withSizeKeepingCentre (14, 14).toFloat();
            if (! r.unsupported)
                drawIcon (g, icons::star(), starBox, r.starred ? colour::accent : colour::textFaint, r.starred);

            box.removeFromLeft (6);
            const auto pillArea = box.removeFromRight (88).withSizeKeepingCentre (84, 20);
            drawStatusPill (g, pillArea, r.statusLabel, r.statusKey);

            box.removeFromRight (6);
            const auto fmtArea = box.removeFromRight (54).withSizeKeepingCentre (50, 20);
            g.setColour (colour::control);
            g.fillRoundedRectangle (fmtArea.toFloat(), 4.0f);
            g.setColour (colour::textDim);
            g.setFont (monoFont (type::caption - 1.0f));
            g.drawText (r.format, fmtArea, juce::Justification::centred, true);

            box.removeFromRight (8);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (r.name, box.removeFromTop (18), juce::Justification::centredLeft, true);

            juce::String sub = r.vendor.isNotEmpty() ? r.vendor : juce::String ("Unknown vendor");
            sub << (r.unsupported ? "  |  Detected only" : (r.instrument ? "  |  Instrument" : "  |  Effect"));
            if (! r.collections.isEmpty())
                sub << "  |  " << r.collections.joinIntoString (", ");
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText (sub, box, juce::Justification::centredLeft, true);
        }

        void listBoxItemClicked (int row, const juce::MouseEvent& e) override
        {
            if (! juce::isPositiveAndBelow (row, static_cast<int> (owner.filteredRows.size())))
                return;
            const auto r = owner.filteredRows[static_cast<size_t> (row)];
            owner.selectedPathKey = engine::normalizePluginPathKey (r.path);
            list.selectRow (row, false, false);
            if (e.mods.isPopupMenu())
            {
                owner.syncInspector();
                list.repaint();
                owner.showRemoveMenu (r, nullptr, true);
                return;
            }
            if (! r.unsupported && e.x < 34)
            {
                const auto key = "plugin:" + r.path;
                owner.studio.browserLibrary().toggleStarred (key);
                owner.studio.saveBrowserLibrary();
                return;
            }
            owner.syncInspector();
            list.repaint();
        }

        void selectedRowsChanged (int lastRowSelected) override
        {
            if (juce::isPositiveAndBelow (lastRowSelected, static_cast<int> (owner.filteredRows.size())))
            {
                owner.selectedPathKey = engine::normalizePluginPathKey (owner.filteredRows[static_cast<size_t> (lastRowSelected)].path);
                owner.syncInspector();
            }
        }

        ThirdPartyPluginsPage& owner;
        juce::ListBox list;
    };

    // =========================================================================
    class ThirdPartyPluginsPage::CollectionMembersComponent final : public juce::Component,
                                                                    private juce::ListBoxModel
    {
    public:
        explicit CollectionMembersComponent (ThirdPartyPluginsPage& o) : owner (o)
        {
            list.setModel (this);
            list.setRowHeight (32);
            addAndMakeVisible (list);
            lookAndFeelChanged();
        }

        void sync()
        {
            members.clear();
            for (const auto& r : owner.allRows)
                if (! r.unsupported)
                    members.push_back (r);
            list.updateContent();
            list.repaint();
        }

        void lookAndFeelChanged() override
        {
            list.setColour (juce::ListBox::backgroundColourId, colour::canvas);
            list.setColour (juce::ListBox::outlineColourId, colour::hairline);
            list.setOutlineThickness (1);
        }

        void resized() override { list.setBounds (getLocalBounds()); }

    private:
        int getNumRows() override { return std::max (1, static_cast<int> (members.size())); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool) override
        {
            g.fillAll (colour::canvas);
            if (members.empty())
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::label));
                g.drawText ("Scan plugins first, then assign them to collections here.", 12, 0, w - 24, h, juce::Justification::centredLeft, true);
                return;
            }
            if (! juce::isPositiveAndBelow (row, static_cast<int> (members.size())))
                return;

            const auto& r = members[static_cast<size_t> (row)];
            const bool inCol = owner.activeCollectionName.isNotEmpty() && r.collections.contains (owner.activeCollectionName, true);
            g.setColour (colour::hairline);
            g.fillRect (8, h - 1, w - 16, 1);

            auto box = juce::Rectangle<int> (10, 0, w - 20, h);
            const auto cb = box.removeFromLeft (18).withSizeKeepingCentre (15, 15).toFloat();
            g.setColour (inCol ? colour::accent : colour::control);
            g.fillRoundedRectangle (cb, 3.0f);
            g.setColour (inCol ? colour::accent : colour::line);
            g.drawRoundedRectangle (cb.reduced (0.5f), 3.0f, 1.0f);
            if (inCol)
            {
                juce::Path tick;
                tick.startNewSubPath (cb.getX() + 3.5f, cb.getCentreY());
                tick.lineTo (cb.getX() + 6.5f, cb.getBottom() - 4.0f);
                tick.lineTo (cb.getRight() - 3.5f, cb.getY() + 4.0f);
                g.setColour (colour::onAccent);
                g.strokePath (tick, juce::PathStrokeType (1.8f));
            }
            box.removeFromLeft (10);
            const auto pill = box.removeFromRight (84).withSizeKeepingCentre (80, 18);
            drawStatusPill (g, pill, r.statusLabel, r.statusKey);
            box.removeFromRight (8);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::medium));
            g.drawText (r.name + "  (" + r.format + ")", box, juce::Justification::centredLeft, true);
        }

        void listBoxItemClicked (int row, const juce::MouseEvent&) override
        {
            if (owner.activeCollectionName.isEmpty() || ! juce::isPositiveAndBelow (row, static_cast<int> (members.size())))
                return;
            const auto& r = members[static_cast<size_t> (row)];
            const bool inCol = r.collections.contains (owner.activeCollectionName, true);
            owner.studio.setPluginInCollection (r.path, owner.activeCollectionName, ! inCol, r.stableId);
        }

        ThirdPartyPluginsPage& owner;
        juce::ListBox list;
        std::vector<RowModel> members;
    };

    // =========================================================================
    ThirdPartyPluginsPage::ThirdPartyPluginsPage (Studio& s, juce::PropertiesFile& p, std::function<void()> foldersChanged)
        : studio (s), props (p), onFoldersChanged (std::move (foldersChanged))
    {
        addAndMakeVisible (subTabs);
        subTabs.onChange = [this] (int idx) { setSubTab (static_cast<SubTab> (idx)); };

        addAndMakeVisible (scanNewBtn);
        addAndMakeVisible (fullRescanBtn);
        addAndMakeVisible (stopScanBtn);
        addAndMakeVisible (scanStatusLabel);
        addAndMakeVisible (sandboxToggle);
        scanNewBtn.onClick = [this] { studio.scanPlugins (false); };
        fullRescanBtn.onClick = [this] { studio.scanPlugins (true); };
        stopScanBtn.onClick = [this] { studio.stopPluginScan(); };
        sandboxToggle.setTooltip ("Host third-party VST3/CLAP/AU/LV2 plugins in isolated worker processes so a plugin crash or hang outputs silence instead of crashing Mr Music Studio (ADR-0179).");
        sandboxToggle.onClick = [this] { studio.setSandboxThirdParty (sandboxToggle.getToggleState()); };
        scanStatusLabel.setFont (font (type::caption));
        scanStatusLabel.setColour (juce::Label::textColourId, colour::textDim);

        // Plugins sub-view
        searchBox.setTextToShowWhenEmpty ("Filter by name, vendor, path...", colour::textFaint);
        searchBox.onTextChange = [this] { rebuildRows(); };
        addAndMakeVisible (searchBox);

        for (auto* box : { &formatFilter, &typeFilter, &statusFilter, &collectionFilter })
        {
            addAndMakeVisible (box);
            box->onChange = [this] { rebuildRows(); };
        }
        formatFilter.addItem ("All formats", 1);
        formatFilter.addItem ("VST3", 2);
        formatFilter.addItem ("CLAP", 3);
        formatFilter.addItem ("AudioUnit", 4);
        formatFilter.addItem ("LV2", 5);
        formatFilter.addItem ("AAX (detected)", 6);
        formatFilter.setSelectedId (1, juce::dontSendNotification);

        typeFilter.addItem ("All types", 1);
        typeFilter.addItem ("Instruments", 2);
        typeFilter.addItem ("Effects", 3);
        typeFilter.setSelectedId (1, juce::dontSendNotification);

        statusFilter.addItem ("All statuses", 1);
        statusFilter.addItem ("Ready", 2);
        statusFilter.addItem ("Hidden", 3);
        statusFilter.addItem ("Disabled", 4);
        statusFilter.addItem ("Quarantined", 5);
        statusFilter.addItem ("Failed", 6);
        statusFilter.addItem ("Missing", 7);
        statusFilter.addItem ("Unsupported", 8);
        statusFilter.setSelectedId (1, juce::dontSendNotification);

        pluginList = std::make_unique<PluginListComponent> (*this);
        addAndMakeVisible (*pluginList);

        addAndMakeVisible (inspectorBox);
        inspTitle.setFont (font (type::body, Weight::semibold));
        inspSub.setFont (font (type::caption));
        inspSub.setColour (juce::Label::textColourId, colour::textDim);
        inspMeta.setFont (font (type::caption));
        inspMeta.setColour (juce::Label::textColourId, colour::textDim);
        inspMeta.setJustificationType (juce::Justification::topLeft);
        for (auto* c : std::initializer_list<juce::Component*> {
                 &inspTitle, &inspSub, &inspMeta, &flagHidden, &flagDisabled, &flagQuarantined,
                 &inspCollectionsBtn, &inspRetestBtn, &inspRevealBtn, &inspCopyBtn, &inspRemoveBtn })
            inspectorBox.addAndMakeVisible (c);

        addChildComponent (bannerActionBtn);
        addChildComponent (bannerDismissBtn);
        bannerActionBtn.onClick = [this]
        {
            if (bannerIsCatalogSyncRetry)
            {
                if (studio.refreshPluginCatalogPersistence())
                {
                    bannerText.clear();
                    bannerIsCatalogSyncRetry = false;
                    refresh();
                }
            }
            else
            {
                reconcilePendingUninstall();
            }
        };
        bannerDismissBtn.onClick = [this]
        {
            bannerText.clear();
            pendingUninstallPaths.clear();
            bannerIsCatalogSyncRetry = false;
            if (onNeedsLayout) onNeedsLayout();
            resized();
            repaint();
        };

        flagHidden.onClick = [this]
        {
            if (const auto* r = selectedRow())
                studio.setPluginHidden (r->path, flagHidden.getToggleState(), r->stableId);
        };
        flagDisabled.onClick = [this]
        {
            if (const auto* r = selectedRow())
                studio.setPluginDisabled (r->path, flagDisabled.getToggleState(), r->stableId);
        };
        flagQuarantined.onClick = [this]
        {
            if (const auto* r = selectedRow())
            {
                if (flagQuarantined.getToggleState())
                    studio.quarantinePlugin (r->path, engine::QuarantineReason::manual, "Quarantined manually in Setup > Third-party plugins.", r->stableId);
                else
                    studio.restoreQuarantinedPlugin (r->path, r->stableId);
            }
        };
        inspCollectionsBtn.onClick = [this]
        {
            const auto* r = selectedRow();
            if (r == nullptr || r->unsupported)
                return;
            juce::PopupMenu menu;
            const auto cols = studio.pluginPolicy().allCollections();
            if (cols.isEmpty())
                menu.addItem ("No collections yet (create one in Collections tab)", false, false, nullptr);
            else
                for (const auto& c : cols)
                {
                    const bool on = r->collections.contains (c, true);
                    menu.addItem (c, true, on, [this, path = r->path, sid = r->stableId, c, on]
                    {
                        studio.setPluginInCollection (path, c, ! on, sid);
                    });
                }
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&inspCollectionsBtn));
        };
        inspRetestBtn.onClick = [this]
        {
            if (const auto* r = selectedRow())
                studio.retestPluginInIsolation (juce::File (r->path));
        };
        inspRevealBtn.onClick = [this]
        {
            if (const auto* r = selectedRow())
                juce::File (r->path).revealToUser();
        };
        inspCopyBtn.onClick = [this]
        {
            if (const auto* r = selectedRow())
                copyPluginDetails (*r);
        };
        inspRemoveBtn.onClick = [this]
        {
            if (const auto* r = selectedRow())
                showRemoveMenu (*r, &inspRemoveBtn, false);
        };

        // Scan & Paths sub-view
        startupScanToggle.setToggleState (props.getBoolValue (setup::key::scanPluginsOnStartup, true), juce::dontSendNotification);
        startupScanToggle.onClick = [this]
        {
            props.setValue (setup::key::scanPluginsOnStartup, startupScanToggle.getToggleState());
            props.saveIfNeeded();
        };
        addFolderBtn.onClick = [this] { addCustomPluginFolder(); };
        resetCacheBtn.onClick = [this] { studio.resetPluginCache(); };
        addChildComponent (startupScanToggle);
        addChildComponent (addFolderBtn);
        addChildComponent (resetCacheBtn);

        // Collections sub-view
        activeCollectionBox.onChange = [this]
        {
            activeCollectionName = activeCollectionBox.getText();
            collectionMembers->sync();
        };
        newCollectionBox.setTextToShowWhenEmpty ("New collection name...", colour::textFaint);
        newCollectionBox.onReturnKey = [this] { createCollection(); };
        addCollectionBtn.onClick = [this] { createCollection(); };
        renameCollectionBtn.onClick = [this] { renameSelectedCollection(); };
        deleteCollectionBtn.onClick = [this] { deleteSelectedCollection(); };
        collectionMembers = std::make_unique<CollectionMembersComponent> (*this);
        addChildComponent (activeCollectionBox);
        addChildComponent (newCollectionBox);
        addChildComponent (addCollectionBtn);
        addChildComponent (renameCollectionBtn);
        addChildComponent (deleteCollectionBtn);
        addChildComponent (*collectionMembers);

        // Quarantine & Recovery sub-view
        toggleSafeModeBtn.onClick = [this] { studio.setSafeModeThirdParty (! studio.isSafeModeThirdParty()); };
        addChildComponent (toggleSafeModeBtn);

        studio.addListener (this);
        refresh();
    }

    ThirdPartyPluginsPage::~ThirdPartyPluginsPage()
    {
        studio.removeListener (this);
    }

    void ThirdPartyPluginsPage::setSubTab (SubTab tab)
    {
        activeTab = tab;
        subTabs.setSelected (static_cast<int> (tab));
        const bool isPlugins = activeTab == SubTab::plugins;
        const bool isScan = activeTab == SubTab::scan;
        const bool isCol = activeTab == SubTab::collections;
        const bool isQ = activeTab == SubTab::quarantine;

        for (auto* c : std::initializer_list<juce::Component*> {
                 &searchBox, &formatFilter, &typeFilter, &statusFilter, &collectionFilter, pluginList.get(), &inspectorBox })
            c->setVisible (isPlugins);

        startupScanToggle.setVisible (isScan);
        addFolderBtn.setVisible (isScan);
        resetCacheBtn.setVisible (isScan);
        for (auto& row : customFolderRows)
        {
            row.scanBtn->setVisible (isScan);
            row.removeBtn->setVisible (isScan);
        }

        for (auto* c : std::initializer_list<juce::Component*> {
                 &activeCollectionBox, &newCollectionBox, &addCollectionBtn, &renameCollectionBtn, &deleteCollectionBtn, collectionMembers.get() })
            c->setVisible (isCol);

        toggleSafeModeBtn.setVisible (isQ);
        for (auto& card : quarantineCards)
        {
            card.retestBtn->setVisible (isQ);
            card.restoreBtn->setVisible (isQ);
            card.keepBtn->setVisible (isQ);
            card.copyBtn->setVisible (isQ);
            card.removeBtn->setVisible (isQ);
        }

        const bool hasBanner = bannerText.isNotEmpty();
        bannerActionBtn.setVisible (hasBanner);
        bannerDismissBtn.setVisible (hasBanner);

        if (onNeedsLayout)
            onNeedsLayout();
        repaint();
    }

    void ThirdPartyPluginsPage::refresh()
    {
        const bool scanning = studio.isScanningPlugins();
        scanNewBtn.setEnabled (! scanning);
        fullRescanBtn.setEnabled (! scanning);
        stopScanBtn.setVisible (scanning);

        const auto& catalog = studio.pluginCatalog().entries();
        const auto& pol = studio.pluginPolicy();
        int ready = 0, quarantined = pol.quarantinedCount();
        for (const auto& e : catalog)
            if (studio.isPluginVisibleInPickers (e))
                ++ready;
        juce::String status;
        if (scanning)
            status = studio.pluginScanStatus();
        else
        {
            status = juce::String (ready) + " ready of " + juce::String (static_cast<int> (catalog.size())) + " discovered";
            if (quarantined > 0)
                status << "  |  " << quarantined << " quarantined";
            if (studio.lastPluginScanTruncated())
                status << "  |  scan limit reached (some folders truncated)";
        }
        scanStatusLabel.setText (status, juce::dontSendNotification);
        sandboxToggle.setToggleState (studio.isSandboxThirdParty(), juce::dontSendNotification);

        syncFilterMenus();
        rebuildRows();
        syncScanPathsView();
        syncCollectionsView();
        syncQuarantineView();
        setSubTab (activeTab);
    }

    void ThirdPartyPluginsPage::syncFilterMenus()
    {
        const auto prev = collectionFilter.getText();
        collectionFilter.clear (juce::dontSendNotification);
        collectionFilter.addItem ("All collections", 1);
        int id = 2;
        for (const auto& c : studio.pluginPolicy().allCollections())
            collectionFilter.addItem (c, id++);
        if (prev.isNotEmpty() && prev != "All collections")
            collectionFilter.setText (prev, juce::dontSendNotification);
        if (collectionFilter.getSelectedId() <= 0)
            collectionFilter.setSelectedId (1, juce::dontSendNotification);
    }

    void ThirdPartyPluginsPage::rebuildRows()
    {
        allRows.clear();
        const auto& pol = studio.pluginPolicy();
        const auto& lib = studio.browserLibrary();
        std::set<juce::String> seenKeys;

        auto classify = [] (RowModel& r, const engine::PluginEntry* e, const engine::PluginPolicyEntry& pe)
        {
            r.hidden = pe.hidden;
            r.disabled = pe.disabled;
            r.quarantined = pe.quarantined;
            r.collections = pe.collections;
            if (e != nullptr && e->isUnsupportedFormat())
            {
                r.unsupported = true;
                r.statusKey = "unsupported";
                r.statusLabel = "Unsupported";
                r.outcomeText = e->error;
            }
            else if (pe.quarantined)
            {
                r.statusKey = "quarantined";
                r.statusLabel = "Quarantined";
                r.outcomeText = pe.quarantineDetail.isNotEmpty() ? pe.quarantineDetail : engine::quarantineReasonLabel (pe.quarantineReason);
            }
            else if (pe.disabled)
            {
                r.statusKey = "disabled";
                r.statusLabel = "Disabled";
                r.outcomeText = "Disabled by user. Blocked from loading; song slots and saved settings stay intact.";
            }
            else if (e != nullptr && ! e->presentOnDisk)
            {
                r.missing = true;
                r.statusKey = "missing";
                r.statusLabel = "Missing";
                r.outcomeText = "Not found on disk (drive offline or uninstalled). Policy, stars and collections are kept.";
            }
            else if (e != nullptr && ! e->usable())
            {
                r.statusKey = "failed";
                r.statusLabel = "Failed";
                r.outcomeText = e->error.isNotEmpty() ? e->error : juce::String ("Validation failed");
            }
            else if (pe.hidden)
            {
                r.statusKey = "hidden";
                r.statusLabel = "Hidden";
                r.outcomeText = "Hidden from Browser and pickers. Existing songs still load this plugin normally.";
            }
            else
            {
                r.statusKey = "ready";
                r.statusLabel = "Ready";
                r.outcomeText = "Validated in isolated probe.";
            }
        };

        for (const auto& e : studio.pluginCatalog().entries())
        {
            RowModel r;
            r.path = e.path;
            r.stableId = e.stableId;
            r.name = e.name;
            r.vendor = e.vendor;
            r.version = e.version;
            r.format = e.format;
            r.category = e.category;
            r.lastScannedUtc = e.lastScannedUtc;
            r.instrument = e.isInstrument;
            r.starred = lib.isStarred ("plugin:" + e.path);
            r.presentInCatalog = true;
            classify (r, &e, pol.entryFor (e.path, e.stableId));
            seenKeys.insert (engine::normalizePluginPathKey (e.path));
            allRows.push_back (std::move (r));
        }

        // Also surface policy-only active entries (e.g. from crash load marker before a scan),
        // while keeping catalog-removed records separated into Retained Safety & Removal History.
        retainedBlockedEntries.clear();
        for (const auto& [key, pe] : pol.entries())
        {
            if (seenKeys.count (key) > 0)
                continue;
            if (pe.removedFromCatalog)
            {
                if (pe.quarantined || pe.disabled)
                    retainedBlockedEntries.push_back (pe);
                continue;
            }
            RowModel r;
            r.path = pe.path.isNotEmpty() ? pe.path : key;
            r.stableId = pe.stableId;
            r.name = juce::File (r.path).getFileNameWithoutExtension();
            r.format = engine::pluginFormatOf (juce::File (r.path));
            if (r.format.isEmpty()) r.format = "Plugin";
            r.starred = lib.isStarred ("plugin:" + r.path);
            r.missing = ! juce::File (r.path).exists();
            classify (r, nullptr, pe);
            allRows.push_back (std::move (r));
        }

        std::sort (allRows.begin(), allRows.end(), [] (const RowModel& a, const RowModel& b)
                   { return a.name.compareIgnoreCase (b.name) < 0; });

        const auto q = searchBox.getText().trim().toLowerCase();
        const auto fmtId = formatFilter.getSelectedId();
        const auto typeId = typeFilter.getSelectedId();
        const auto stId = statusFilter.getSelectedId();
        const auto colText = collectionFilter.getSelectedId() > 1 ? collectionFilter.getText() : juce::String();

        filteredRows.clear();
        for (const auto& r : allRows)
        {
            if (fmtId == 2 && r.format != "VST3") continue;
            if (fmtId == 3 && r.format != "CLAP") continue;
            if (fmtId == 4 && r.format != "AudioUnit") continue;
            if (fmtId == 5 && r.format != "LV2") continue;
            if (fmtId == 6 && r.format != "AAX") continue;
            if (typeId == 2 && ! r.instrument) continue;
            if (typeId == 3 && (r.instrument || r.unsupported)) continue;
            if (stId == 2 && r.statusKey != "ready") continue;
            if (stId == 3 && ! r.hidden) continue;
            if (stId == 4 && ! r.disabled) continue;
            if (stId == 5 && ! r.quarantined) continue;
            if (stId == 6 && r.statusKey != "failed") continue;
            if (stId == 7 && ! r.missing) continue;
            if (stId == 8 && ! r.unsupported) continue;
            if (colText.isNotEmpty() && ! r.collections.contains (colText, true)) continue;
            if (q.isNotEmpty())
            {
                const auto hay = (r.name + " " + r.vendor + " " + r.format + " " + r.path + " " + r.collections.joinIntoString (" ")).toLowerCase();
                if (! hay.contains (q))
                    continue;
            }
            filteredRows.push_back (r);
        }

        if (selectedRow() == nullptr && ! filteredRows.empty())
            selectedPathKey = engine::normalizePluginPathKey (filteredRows.front().path);
        pluginList->sync();
        syncInspector();
    }

    const ThirdPartyPluginsPage::RowModel* ThirdPartyPluginsPage::selectedRow() const
    {
        for (const auto& r : filteredRows)
            if (engine::normalizePluginPathKey (r.path) == selectedPathKey)
                return &r;
        return nullptr;
    }

    void ThirdPartyPluginsPage::syncInspector()
    {
        const auto* r = selectedRow();
        const bool has = r != nullptr;
        inspTitle.setText (has ? r->name : juce::String ("No plugin selected"), juce::dontSendNotification);
        if (! has)
        {
            inspSub.setText ("Select a plugin on the left to inspect metadata, policy flags and collections.", juce::dontSendNotification);
            inspMeta.setText ({}, juce::dontSendNotification);
            for (auto* b : std::initializer_list<juce::Component*> {
                     &flagHidden, &flagDisabled, &flagQuarantined, &inspCollectionsBtn, &inspRetestBtn, &inspRevealBtn, &inspCopyBtn, &inspRemoveBtn })
                b->setEnabled (false);
            inspRemoveBtn.setTooltip ("Select a Disabled, Failed, Quarantined or confirmed Missing third-party plugin to remove.");
            return;
        }
        inspSub.setText ((r->vendor.isNotEmpty() ? r->vendor + "  |  " : juce::String())
                             + r->format + (r->version.isNotEmpty() ? " " + r->version : juce::String())
                             + "  |  " + r->statusLabel,
                         juce::dontSendNotification);
        juce::String meta;
        meta << "Role: " << (r->unsupported ? "Detected only (AAX)" : (r->instrument ? "Instrument" : "Effect")) << "\n";
        if (r->stableId.isNotEmpty()) meta << "ID: " << r->stableId << "\n";
        if (r->lastScannedUtc.isNotEmpty()) meta << "Scanned: " << r->lastScannedUtc << "\n";
        meta << "Path: " << r->path << "\n";
        meta << "Status: " << r->outcomeText;
        inspMeta.setText (meta, juce::dontSendNotification);

        const bool manageable = ! r->unsupported;
        flagHidden.setEnabled (manageable);
        flagDisabled.setEnabled (manageable);
        flagQuarantined.setEnabled (manageable);
        flagHidden.setToggleState (r->hidden, juce::dontSendNotification);
        flagDisabled.setToggleState (r->disabled, juce::dontSendNotification);
        flagQuarantined.setToggleState (r->quarantined, juce::dontSendNotification);
        inspCollectionsBtn.setEnabled (manageable);
        inspRetestBtn.setEnabled (manageable && ! studio.isScanningPlugins() && juce::File (r->path).exists());
        inspRevealBtn.setEnabled (juce::File (r->path).exists());
        inspCopyBtn.setEnabled (true);

        const auto elig = studio.evaluatePluginRemoval (r->path, r->stableId);
        inspRemoveBtn.setEnabled (elig.eligibleForAnyRemoval);
        inspRemoveBtn.setTooltip (elig.eligibleForAnyRemoval
                                      ? "Uninstall, move a standalone plugin to " + engine::PluginRemovalOsAdapter::platformDefault().trashDisplayName() + ", or remove from the plugin list"
                                      : elig.ineligibleReason);
    }

    void ThirdPartyPluginsPage::syncScanPathsView()
    {
        for (auto& row : customFolderRows)
        {
            removeChildComponent (row.scanBtn.get());
            removeChildComponent (row.removeBtn.get());
        }
        customFolderRows.clear();

        const auto& custom = studio.folders().plugins;
        for (int i = 0; i < custom.size(); ++i)
        {
            CustomFolderRow row;
            row.path = custom[i];
            row.connected = juce::File (row.path).isDirectory();
            row.scanBtn = std::make_unique<juce::TextButton> ("Scan folder");
            row.scanBtn->setEnabled (row.connected && ! studio.isScanningPlugins());
            row.scanBtn->onClick = [this, path = row.path] { studio.scanPluginFolder (juce::File (path), false); };
            row.removeBtn = std::make_unique<juce::TextButton> ("Remove");
            row.removeBtn->onClick = [this, i] { removeCustomPluginFolder (i); };
            addChildComponent (*row.scanBtn);
            addChildComponent (*row.removeBtn);
            customFolderRows.push_back (std::move (row));
        }
        startupScanToggle.setToggleState (props.getBoolValue (setup::key::scanPluginsOnStartup, true), juce::dontSendNotification);
    }

    void ThirdPartyPluginsPage::syncCollectionsView()
    {
        const auto cols = studio.pluginPolicy().allCollections();
        activeCollectionBox.clear (juce::dontSendNotification);
        int id = 1;
        for (const auto& c : cols)
            activeCollectionBox.addItem (c, id++);
        if (activeCollectionName.isEmpty() || ! cols.contains (activeCollectionName, true))
            activeCollectionName = cols.isEmpty() ? juce::String() : cols[0];
        if (activeCollectionName.isNotEmpty())
            activeCollectionBox.setText (activeCollectionName, juce::dontSendNotification);
        renameCollectionBtn.setEnabled (activeCollectionName.isNotEmpty());
        deleteCollectionBtn.setEnabled (activeCollectionName.isNotEmpty());
        collectionMembers->sync();
    }

    void ThirdPartyPluginsPage::syncQuarantineView()
    {
        for (auto& card : quarantineCards)
        {
            removeChildComponent (card.retestBtn.get());
            removeChildComponent (card.restoreBtn.get());
            removeChildComponent (card.keepBtn.get());
            removeChildComponent (card.copyBtn.get());
            removeChildComponent (card.removeBtn.get());
        }
        quarantineCards.clear();

        toggleSafeModeBtn.setButtonText (studio.isSafeModeThirdParty() ? "Enable third-party plugins"
                                                                       : "Switch song to Safe Mode");

        for (const auto& r : allRows)
        {
            if (! r.quarantined)
                continue;
            QuarantineCard card;
            card.row = r;
            card.retestBtn = std::make_unique<juce::TextButton> ("Retest in isolation");
            card.retestBtn->setEnabled (! studio.isScanningPlugins() && juce::File (r.path).exists());
            card.retestBtn->onClick = [this, path = r.path] { studio.retestPluginInIsolation (juce::File (path)); };
            card.restoreBtn = std::make_unique<juce::TextButton> ("Restore");
            card.restoreBtn->onClick = [this, path = r.path, sid = r.stableId] { studio.restoreQuarantinedPlugin (path, sid); };
            card.keepBtn = std::make_unique<juce::TextButton> ("Keep blocked");
            card.keepBtn->onClick = [this, name = r.name] { studio.setMessage (name + " stays quarantined and blocked from loading."); };
            card.copyBtn = std::make_unique<juce::TextButton> ("Copy details");
            card.copyBtn->onClick = [this, r] { copyPluginDetails (r); };
            card.removeBtn = std::make_unique<juce::TextButton> ("Remove...");
            const auto elig = studio.evaluatePluginRemoval (r.path, r.stableId);
            card.removeBtn->setEnabled (elig.eligibleForAnyRemoval);
            card.removeBtn->setTooltip (elig.eligibleForAnyRemoval
                                            ? "Uninstall, move to " + engine::PluginRemovalOsAdapter::platformDefault().trashDisplayName() + ", or remove from list"
                                            : elig.ineligibleReason);
            auto* rawRemoveBtn = card.removeBtn.get();
            card.removeBtn->onClick = [this, r, rawRemoveBtn] { showRemoveMenu (r, rawRemoveBtn, false); };
            addChildComponent (*card.retestBtn);
            addChildComponent (*card.restoreBtn);
            addChildComponent (*card.keepBtn);
            addChildComponent (*card.copyBtn);
            addChildComponent (*card.removeBtn);
            quarantineCards.push_back (std::move (card));
        }
    }

    void ThirdPartyPluginsPage::addCustomPluginFolder()
    {
        chooser = std::make_unique<juce::FileChooser> ("Add a plugin folder",
                                                       juce::File::getSpecialLocation (juce::File::userHomeDirectory), juce::String(), true);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc)
                              {
                                  const auto folder = fc.getResult();
                                  if (folder == juce::File())
                                      return;
                                  auto f = studio.folders();
                                  if (const auto problem = setup::addFolder (f.plugins, folder, appProgramFolder()); problem.isNotEmpty())
                                  {
                                      juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Folder not added", problem);
                                      return;
                                  }
                                  studio.setFolders (f);
                                  setup::saveFolders (props, f);
                                  if (onFoldersChanged)
                                      onFoldersChanged();
                                  refresh();
                                  studio.scanPluginFolder (folder, false);
                              });
    }

    void ThirdPartyPluginsPage::removeCustomPluginFolder (int index)
    {
        auto f = studio.folders();
        if (! juce::isPositiveAndBelow (index, f.plugins.size()))
            return;
        f.plugins.remove (index);
        studio.setFolders (f);
        setup::saveFolders (props, f);
        if (onFoldersChanged)
            onFoldersChanged();
        refresh();
    }

    void ThirdPartyPluginsPage::createCollection()
    {
        const auto name = newCollectionBox.getText().trim();
        if (name.isEmpty())
            return;
        studio.addPluginCollection (name);
        activeCollectionName = name;
        newCollectionBox.clear();
        refresh();
    }

    void ThirdPartyPluginsPage::renameSelectedCollection()
    {
        if (activeCollectionName.isEmpty())
            return;
        auto* box = new juce::AlertWindow ("Rename collection", "Rename \"" + activeCollectionName + "\":",
                                           juce::MessageBoxIconType::NoIcon, this);
        box->addTextEditor ("name", activeCollectionName, "Name");
        box->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
        box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        box->enterModalState (true, juce::ModalCallbackFunction::create (
                                        [safe = juce::Component::SafePointer<ThirdPartyPluginsPage> (this), box, oldName = activeCollectionName] (int r)
                                        {
                                            if (r == 1 && safe != nullptr)
                                            {
                                                const auto next = box->getTextEditorContents ("name").trim();
                                                if (next.isNotEmpty())
                                                {
                                                    safe->studio.renamePluginCollection (oldName, next);
                                                    safe->activeCollectionName = next;
                                                    safe->refresh();
                                                }
                                            }
                                        }),
                              true);
    }

    void ThirdPartyPluginsPage::deleteSelectedCollection()
    {
        if (activeCollectionName.isEmpty())
            return;
        studio.removePluginCollection (activeCollectionName);
        activeCollectionName.clear();
        refresh();
    }

    void ThirdPartyPluginsPage::copyPluginDetails (const RowModel& r)
    {
        juce::String text;
        text << "Plugin: " << r.name << "\n"
             << "Vendor: " << r.vendor << "\n"
             << "Format: " << r.format << " " << r.version << "\n"
             << "Status: " << r.statusLabel << "\n"
             << "Stable ID: " << r.stableId << "\n"
             << "Path: " << r.path << "\n"
             << "Detail: " << r.outcomeText << "\n";
        juce::SystemClipboard::copyTextToClipboard (text);
        studio.setMessage ("Copied diagnostics for " + r.name + " to the clipboard.");
    }

    void ThirdPartyPluginsPage::selectPluginByPath (const juce::String& path)
    {
        selectedPathKey = engine::normalizePluginPathKey (path);
        if (pluginList != nullptr)
            pluginList->sync();
        syncInspector();
        repaint();
    }

    void ThirdPartyPluginsPage::showRemoveMenu (const RowModel& row, juce::Component* targetComponent, bool includeRowActions)
    {
        const auto elig = studio.evaluatePluginRemoval (row.path, row.stableId);
        const auto trashName = engine::PluginRemovalOsAdapter::platformDefault().trashDisplayName();
        const bool existsOnDisk = juce::File (row.path).exists();
        const bool manageable = ! row.unsupported;

        juce::PopupMenu menu;
        if (includeRowActions && manageable)
        {
            menu.addItem (row.disabled ? "Enable plugin" : "Disable (block loading)", true, false,
                          [safe = juce::Component::SafePointer<ThirdPartyPluginsPage> (this), path = row.path, sid = row.stableId, dis = row.disabled]
                          {
                              if (safe != nullptr)
                                  safe->studio.setPluginDisabled (path, ! dis, sid);
                          });
            menu.addItem (row.hidden ? "Show in Browser & Picker" : "Hide from Browser & Picker", true, false,
                          [safe = juce::Component::SafePointer<ThirdPartyPluginsPage> (this), path = row.path, sid = row.stableId, hid = row.hidden]
                          {
                              if (safe != nullptr)
                                  safe->studio.setPluginHidden (path, ! hid, sid);
                          });
            menu.addItem ("Retest in isolation", ! studio.isScanningPlugins() && existsOnDisk, false,
                          [safe = juce::Component::SafePointer<ThirdPartyPluginsPage> (this), path = row.path]
                          {
                              if (safe != nullptr)
                                  safe->studio.retestPluginInIsolation (juce::File (path));
                          });
            menu.addSeparator();
        }

        if (! elig.eligibleForAnyRemoval)
        {
            menu.addItem (elig.ineligibleReason.isNotEmpty() ? elig.ineligibleReason
                                                             : juce::String ("Removal is available only for Disabled, Failed or Quarantined plugins"),
                          false, false, nullptr);
        }
        else
        {
            const auto uninstallLabel = elig.canUninstall
                                            ? ("Uninstall... (" + elig.uninstallInfo.displayName + ")")
                                            : ("Uninstall... (unavailable)");
            menu.addItem (uninstallLabel, elig.canUninstall, false,
                          [safe = juce::Component::SafePointer<ThirdPartyPluginsPage> (this), elig]
                          {
                              if (safe != nullptr)
                                  safe->showRemovalConfirmation (engine::PluginRemovalAction::uninstall, elig);
                          });

            const auto trashLabel = elig.canMoveToTrash
                                        ? ("Move to " + trashName + "...")
                                        : ("Move to " + trashName + "... (use Uninstall or Reveal)");
            menu.addItem (trashLabel, elig.canMoveToTrash, false,
                          [safe = juce::Component::SafePointer<ThirdPartyPluginsPage> (this), elig]
                          {
                              if (safe != nullptr)
                                  safe->showRemovalConfirmation (engine::PluginRemovalAction::moveToTrash, elig);
                          });

            menu.addItem ("Remove from list...", elig.canRemoveFromList, false,
                          [safe = juce::Component::SafePointer<ThirdPartyPluginsPage> (this), elig]
                          {
                              if (safe != nullptr)
                                  safe->showRemovalConfirmation (engine::PluginRemovalAction::removeFromList, elig);
                          });
        }

        menu.addSeparator();
        menu.addItem ("Reveal", existsOnDisk, false, [path = row.path] { juce::File (path).revealToUser(); });
        menu.addItem ("Copy details", true, false,
                      [safe = juce::Component::SafePointer<ThirdPartyPluginsPage> (this), row]
                      {
                          if (safe != nullptr)
                              safe->copyPluginDetails (row);
                      });

        auto opts = juce::PopupMenu::Options();
        if (targetComponent != nullptr)
            opts = opts.withTargetComponent (targetComponent);
        else
            opts = opts.withTargetComponent (this).withMousePosition();
        menu.showMenuAsync (opts);
    }

    void ThirdPartyPluginsPage::showRemovalConfirmation (engine::PluginRemovalAction action, const engine::PluginRemovalEligibility& elig)
    {
        const auto trashName = engine::PluginRemovalOsAdapter::platformDefault().trashDisplayName();
        juce::String title, confirmLabel;
        if (action == engine::PluginRemovalAction::uninstall)
        {
            title = "Open uninstaller for " + elig.name + "?";
            confirmLabel = "Open Uninstaller";
        }
        else if (action == engine::PluginRemovalAction::moveToTrash)
        {
            title = "Move " + elig.name + " to the " + trashName + "?";
            confirmLabel = "Move to " + trashName;
        }
        else
        {
            title = "Remove " + elig.name + " from plugin list?";
            confirmLabel = "Remove from list";
        }

        const auto body = engine::formatRemovalConfirmationText (action, elig, trashName);
        auto* box = new juce::AlertWindow (title, body, juce::MessageBoxIconType::WarningIcon, this);
        // Cancel is added first as the safe default; Escape and closing the window cancel cleanly.
        box->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        box->addButton (confirmLabel, 1);
        box->enterModalState (true, juce::ModalCallbackFunction::create (
                                        [safe = juce::Component::SafePointer<ThirdPartyPluginsPage> (this), action, elig] (int result)
                                        {
                                            if (result == 1 && safe != nullptr)
                                                safe->executeConfirmedRemoval (action, elig);
                                        }),
                              true);
    }

    void ThirdPartyPluginsPage::executeConfirmedRemoval (engine::PluginRemovalAction action, const engine::PluginRemovalEligibility& prechecked)
    {
        const auto res = studio.performPluginRemoval (action, prechecked);
        if (res.status == engine::RemovalStatus::uninstallOpened)
        {
            pendingUninstallPaths.clear();
            pendingUninstallPaths.add (prechecked.path);
            for (const auto& sib : prechecked.siblingFormatPaths)
            {
                const auto colon = sib.indexOf (": ");
                if (colon > 0)
                    pendingUninstallPaths.addIfNotAlreadyThere (sib.substring (colon + 2));
            }
            bannerIsCatalogSyncRetry = false;
            bannerActionBtn.setButtonText ("Check again");
            bannerText = res.summary;
        }
        else if (res.status == engine::RemovalStatus::catalogSaveFailedAfterMove)
        {
            pendingUninstallPaths.clear();
            bannerIsCatalogSyncRetry = true;
            bannerActionBtn.setButtonText ("Refresh");
            bannerText = res.summary;
        }
        else if (res.status != engine::RemovalStatus::succeeded && res.status != engine::RemovalStatus::cancelled)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, res.summary, res.detail);
        }
        refresh();
    }

    void ThirdPartyPluginsPage::reconcilePendingUninstall()
    {
        if (pendingUninstallPaths.isEmpty())
            return;
        const auto report = studio.reconcilePluginUninstall (pendingUninstallPaths);
        bool anyRemaining = false;
        for (const auto& item : report.items)
            if (item.state == engine::ReconcileState::stillInstalled || item.state == engine::ReconcileState::removalPending)
                anyRemaining = true;
        if (! anyRemaining)
        {
            bannerText.clear();
            pendingUninstallPaths.clear();
        }
        else
        {
            bannerText = report.summary + " Finish uninstalling externally, then click Check again.";
        }
        refresh();
    }

    void ThirdPartyPluginsPage::mouseDown (const juce::MouseEvent& e)
    {
        if (activeTab == SubTab::quarantine && e.mods.isPopupMenu())
        {
            for (const auto& card : quarantineCards)
            {
                if (card.bounds.contains (e.getPosition()))
                {
                    showRemoveMenu (card.row, nullptr, true);
                    return;
                }
            }
        }
        juce::Component::mouseDown (e);
    }

    int ThirdPartyPluginsPage::layout (int width)
    {
        const int innerW = std::max (420, width - padX * 2);
        int y = padTop;

        // Heading + intro space (painted in paint())
        y += 64;

        // Scan action row
        const int btnH = size::controlHeight;
        scanNewBtn.setBounds (padX, y, 146, btnH);
        fullRescanBtn.setBounds (padX + 154, y, 100, btnH);
        int statusX = padX + 262;
        if (stopScanBtn.isVisible())
        {
            stopScanBtn.setBounds (statusX, y, 86, btnH);
            statusX += 94;
        }
        scanStatusLabel.setBounds (statusX, y, std::max (80, padX + innerW - statusX), btnH);
        y += btnH + 8;

        // Sandbox isolation toggle (P2-5, ADR-0179)
        sandboxToggle.setBounds (padX, y, innerW, 26);
        y += 32;

        // Sub-tabs
        subTabs.setBounds (padX, y, innerW, 30);
        y += 40;

        if (bannerText.isNotEmpty())
        {
            const int bannerH = 44;
            bannerBounds = { padX, y, innerW, bannerH };
            bannerDismissBtn.setBounds (padX + innerW - 76, y + 9, 68, 26);
            bannerActionBtn.setBounds (padX + innerW - 182, y + 9, 100, 26);
            y += bannerH + 10;
        }
        else
        {
            bannerBounds = {};
        }

        if (activeTab == SubTab::plugins)
        {
            // Filter toolbar (adapts cleanly to narrow 760px window where innerW ~ 480)
            const bool compact = innerW < 560;
            if (compact)
            {
                searchBox.setBounds (padX, y, innerW, btnH);
                y += btnH + 6;
                const int fw = (innerW - 18) / 4;
                formatFilter.setBounds (padX, y, fw, btnH);
                typeFilter.setBounds (padX + fw + 6, y, fw, btnH);
                statusFilter.setBounds (padX + (fw + 6) * 2, y, fw, btnH);
                collectionFilter.setBounds (padX + (fw + 6) * 3, y, innerW - (fw + 6) * 3, btnH);
                y += btnH + 10;
            }
            else
            {
                const int sw = std::max (140, innerW - 388);
                searchBox.setBounds (padX, y, sw, btnH);
                int x = padX + sw + 6;
                formatFilter.setBounds (x, y, 90, btnH); x += 96;
                typeFilter.setBounds (x, y, 88, btnH); x += 94;
                statusFilter.setBounds (x, y, 94, btnH); x += 100;
                collectionFilter.setBounds (x, y, padX + innerW - x, btnH);
                y += btnH + 10;
            }

            if (compact)
            {
                pluginList->setBounds (padX, y, innerW, 220);
                y += 230;
                inspectorBox.setBounds (padX, y, innerW, 286);
                y += 298;
            }
            else
            {
                const int inspW = 248;
                const int listW = innerW - inspW - 12;
                const int splitH = 408;
                pluginList->setBounds (padX, y, listW, splitH);
                inspectorBox.setBounds (padX + listW + 12, y, inspW, splitH);
                y += splitH + 16;
            }

            auto ir = inspectorBox.getLocalBounds().reduced (10);
            inspTitle.setBounds (ir.removeFromTop (20));
            inspSub.setBounds (ir.removeFromTop (16));
            ir.removeFromTop (6);
            const int metaH = std::max (54, ir.getHeight() - 192);
            inspMeta.setBounds (ir.removeFromTop (metaH));
            ir.removeFromTop (6);
            flagHidden.setBounds (ir.removeFromTop (24));
            flagDisabled.setBounds (ir.removeFromTop (24));
            flagQuarantined.setBounds (ir.removeFromTop (24));
            ir.removeFromTop (8);
            auto row1 = ir.removeFromTop (26);
            inspRetestBtn.setBounds (row1.removeFromLeft (row1.getWidth() / 2 - 3));
            row1.removeFromLeft (6);
            inspCollectionsBtn.setBounds (row1);
            ir.removeFromTop (6);
            auto row2 = ir.removeFromTop (26);
            inspRevealBtn.setBounds (row2.removeFromLeft (row2.getWidth() / 2 - 3));
            row2.removeFromLeft (6);
            inspCopyBtn.setBounds (row2);
            ir.removeFromTop (6);
            inspRemoveBtn.setBounds (ir.removeFromTop (26));
        }
        else if (activeTab == SubTab::scan)
        {
            y += 22; // "Platform format support" heading
            const auto caps = engine::platformFormatCapabilities();
            const int capH = static_cast<int> (caps.size()) * 28 + 10;
            scanCapsBounds = { padX, y, innerW, capH };
            y += capH + 28;

            const auto stdDirs = engine::standardPluginFolders();
            const int stdH = std::max (1, stdDirs.size()) * 28 + 10;
            stdFoldersBounds = { padX, y, innerW, stdH };
            y += stdH + 28;

            const int customRowsH = std::max (1, static_cast<int> (customFolderRows.size())) * 36 + 8;
            customFoldersBounds = { padX, y, innerW, customRowsH };
            for (int i = 0; i < static_cast<int> (customFolderRows.size()); ++i)
            {
                const int ry = y + 4 + i * 36;
                customFolderRows[static_cast<size_t> (i)].removeBtn->setBounds (padX + innerW - 76, ry + 5, 68, 24);
                customFolderRows[static_cast<size_t> (i)].scanBtn->setBounds (padX + innerW - 172, ry + 5, 90, 24);
            }
            y += customRowsH + 10;

            addFolderBtn.setBounds (padX, y, 168, btnH);
            resetCacheBtn.setBounds (padX + innerW - 134, y, 134, btnH);
            y += btnH + 12;
            startupScanToggle.setBounds (padX, y, innerW, 26);
            y += 40;
        }
        else if (activeTab == SubTab::collections)
        {
            y += 26; // intro hint
            auto topRow = juce::Rectangle<int> (padX, y, innerW, btnH);
            activeCollectionBox.setBounds (topRow.removeFromLeft (std::min (220, innerW / 2)));
            topRow.removeFromLeft (8);
            renameCollectionBtn.setBounds (topRow.removeFromLeft (84));
            topRow.removeFromLeft (6);
            deleteCollectionBtn.setBounds (topRow.removeFromLeft (72));
            y += btnH + 8;

            auto addRow = juce::Rectangle<int> (padX, y, innerW, btnH);
            newCollectionBox.setBounds (addRow.removeFromLeft (std::min (260, innerW - 80)));
            addRow.removeFromLeft (8);
            addCollectionBtn.setBounds (addRow.removeFromLeft (64));
            y += btnH + 12;

            collectionMembers->setBounds (padX, y, innerW, 280);
            y += 296;
        }
        else if (activeTab == SubTab::quarantine)
        {
            safeCardBounds = { padX, y, innerW, 66 };
            toggleSafeModeBtn.setBounds (padX + innerW - 188, y + 19, 176, 28);
            y += 80;

            const bool compactQ = innerW < 560;
            if (quarantineCards.empty())
            {
                y += 64;
            }
            else
            {
                for (auto& card : quarantineCards)
                {
                    const int cardH = compactQ ? 146 : 114;
                    card.bounds = { padX, y, innerW, cardH };
                    int bx = padX + 12;
                    int by = y + 76;
                    card.retestBtn->setBounds (bx, by, 130, 26); bx += 136;
                    card.restoreBtn->setBounds (bx, by, 72, 26); bx += 78;
                    card.keepBtn->setBounds (bx, by, 98, 26); bx += 104;
                    if (compactQ)
                    {
                        bx = padX + 12;
                        by += 32;
                    }
                    card.copyBtn->setBounds (bx, by, 92, 26); bx += 98;
                    card.removeBtn->setBounds (bx, by, 84, 26);
                    y += cardH + 12;
                }
            }

            if (! retainedBlockedEntries.empty())
            {
                y += 22; // heading
                const int rh = static_cast<int> (retainedBlockedEntries.size()) * 40 + 12;
                retainedBounds = { padX, y, innerW, rh };
                y += rh + 12;
            }
            else
            {
                retainedBounds = {};
            }

            const auto& hist = studio.pluginPolicy().removalHistory();
            if (! hist.empty())
            {
                y += 22; // heading
                const int shownHist = std::min (static_cast<int> (hist.size()), 8);
                const int hh = shownHist * 36 + 12;
                historyBounds = { padX, y, innerW, hh };
                y += hh + 12;
            }
            else
            {
                historyBounds = {};
            }
            y += 16;
        }

        cachedHeight = y;
        return cachedHeight;
    }

    void ThirdPartyPluginsPage::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);
        const int innerW = std::max (420, getWidth() - padX * 2);

        // Header
        g.setColour (colour::text);
        g.setFont (currentLook().editorialHeadings ? displayFont (type::display + 6.0f) : font (type::title + 4.0f, Weight::semibold));
        g.drawText ("Third-party plugins", padX, padTop, innerW, 28, juce::Justification::centredLeft);
        g.setColour (colour::textDim);
        g.setFont (font (type::label));
        g.drawFittedText ("Scan, organize, hide, disable and recover external VST3, CLAP, AU and LV2 plugins. "
                          "Built-in Mr plugins stay managed separately and are never hidden or quarantined here.",
                          padX, padTop + 30, innerW, 30, juce::Justification::topLeft, 2);

        if (! bannerBounds.isEmpty() && bannerText.isNotEmpty())
        {
            g.setColour (colour::warning.withAlpha (0.14f));
            g.fillRoundedRectangle (bannerBounds.toFloat(), size::radiusSmall);
            g.setColour (colour::warning.withAlpha (0.65f));
            g.drawRoundedRectangle (bannerBounds.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
            g.setColour (colour::text);
            g.setFont (font (type::caption, Weight::medium));
            g.drawFittedText (bannerText, bannerBounds.reduced (12, 4).withTrimmedRight (188),
                              juce::Justification::centredLeft, 2);
        }

        if (activeTab == SubTab::plugins)
        {
            const auto r = inspectorBox.getBounds().toFloat();
            g.setColour (colour::raised);
            g.fillRoundedRectangle (r, size::radiusSmall);
            g.setColour (colour::hairline);
            g.drawRoundedRectangle (r.reduced (0.5f), size::radiusSmall, 1.0f);
        }
        else if (activeTab == SubTab::scan)
        {
            auto drawSectionTitle = [&] (const juce::String& title, int topY)
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText (title.toUpperCase(), padX, topY - 20, innerW, 16, juce::Justification::centredLeft);
            };
            auto drawBox = [&] (juce::Rectangle<int> b)
            {
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (b.toFloat(), size::radiusSmall);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (b.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
            };

            drawSectionTitle ("Platform format support", scanCapsBounds.getY());
            drawBox (scanCapsBounds);
            const auto caps = engine::platformFormatCapabilities();
            for (int i = 0; i < static_cast<int> (caps.size()); ++i)
            {
                auto row = juce::Rectangle<int> (scanCapsBounds.getX() + 10, scanCapsBounds.getY() + 5 + i * 28,
                                                 scanCapsBounds.getWidth() - 20, 28);
                if (i > 0)
                {
                    g.setColour (colour::hairline);
                    g.fillRect (row.getX(), row.getY(), row.getWidth(), 1);
                }
                g.setColour (colour::text);
                g.setFont (font (type::label, Weight::semibold));
                g.drawText (caps[static_cast<size_t> (i)].format, row.removeFromLeft (86), juce::Justification::centredLeft);
                const auto badge = row.removeFromRight (96).withSizeKeepingCentre (92, 18);
                const auto& cap = caps[static_cast<size_t> (i)];
                drawStatusPill (g, badge, cap.hosted ? "Hosted" : (cap.detectedOnly ? "Detected only" : "Unavailable"),
                                cap.hosted ? "ready" : (cap.detectedOnly ? "unsupported" : "hidden"));
                g.setColour (colour::textDim);
                g.setFont (font (type::caption));
                g.drawText (cap.note, row.reduced (4, 0), juce::Justification::centredLeft, true);
            }

            drawSectionTitle ("Standard OS plugin folders", stdFoldersBounds.getY());
            drawBox (stdFoldersBounds);
            const auto stdDirs = engine::standardPluginFolders();
            for (int i = 0; i < stdDirs.size(); ++i)
            {
                auto row = juce::Rectangle<int> (stdFoldersBounds.getX() + 10, stdFoldersBounds.getY() + 5 + i * 28,
                                                 stdFoldersBounds.getWidth() - 20, 28);
                if (i > 0)
                {
                    g.setColour (colour::hairline);
                    g.fillRect (row.getX(), row.getY(), row.getWidth(), 1);
                }
                const bool exists = stdDirs[i].isDirectory();
                const auto badge = row.removeFromRight (92).withSizeKeepingCentre (86, 18);
                drawStatusPill (g, badge, exists ? "Found" : "Not present", exists ? "ready" : "hidden");
                g.setColour (exists ? colour::text : colour::textDim);
                g.setFont (monoFont (type::caption));
                g.drawText (stdDirs[i].getFullPathName(), row, juce::Justification::centredLeft, true);
            }

            drawSectionTitle ("Your custom plugin folders", customFoldersBounds.getY());
            drawBox (customFoldersBounds);
            if (customFolderRows.empty())
            {
                g.setColour (colour::textFaint);
                g.setFont (font (type::label));
                g.drawText ("No extra folders. Add one if an installer placed VST3, CLAP, AU or LV2 plugins elsewhere.",
                            customFoldersBounds.reduced (10, 0), juce::Justification::centredLeft, true);
            }
            for (int i = 0; i < static_cast<int> (customFolderRows.size()); ++i)
            {
                const auto& cf = customFolderRows[static_cast<size_t> (i)];
                auto row = juce::Rectangle<int> (customFoldersBounds.getX() + 10, customFoldersBounds.getY() + 4 + i * 36,
                                                 customFoldersBounds.getWidth() - 190, 36);
                if (i > 0)
                {
                    g.setColour (colour::hairline);
                    g.fillRect (customFoldersBounds.getX() + 10, row.getY(), customFoldersBounds.getWidth() - 20, 1);
                }
                g.setColour (cf.connected ? colour::text : colour::warning);
                g.setFont (monoFont (type::caption));
                g.drawText (cf.connected ? cf.path : cf.path + "  (offline - entries preserved)", row, juce::Justification::centredLeft, true);
            }
        }
        else if (activeTab == SubTab::collections)
        {
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawText ("Virtual collections filter Browser > Plugins without moving or renaming plugin files on disk.",
                        padX, activeCollectionBox.getY() - 22, innerW, 18, juce::Justification::centredLeft, true);
        }
        else if (activeTab == SubTab::quarantine)
        {
            // Safe Song Recovery card
            const bool safe = studio.isSafeModeThirdParty();
            g.setColour (safe ? colour::warning.withAlpha (0.14f) : colour::canvas);
            g.fillRoundedRectangle (safeCardBounds.toFloat(), size::radiusSmall);
            g.setColour (safe ? colour::warning : colour::hairline);
            g.drawRoundedRectangle (safeCardBounds.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
            auto sr = safeCardBounds.reduced (12, 8).withTrimmedRight (194);
            g.setColour (colour::text);
            g.setFont (font (type::label, Weight::semibold));
            g.drawText (safe ? "Safe Song Recovery is active" : "Safe Song Recovery", sr.removeFromTop (20), juce::Justification::centredLeft);
            g.setColour (colour::textDim);
            g.setFont (font (type::caption));
            g.drawFittedText (safe ? "Third-party plugins are bypassed while built-in Mr effects stay active and all saved plugin states remain intact."
                                   : "Use File > Open without third-party plugins to rescue any song safely without losing plugin slots or saved settings.",
                              sr, juce::Justification::topLeft, 2);

            if (quarantineCards.empty())
            {
                const auto emptyBox = juce::Rectangle<int> (padX, safeCardBounds.getBottom() + 14, innerW, 52);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (emptyBox.toFloat(), size::radiusSmall);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (emptyBox.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
                g.setColour (colour::textDim);
                g.setFont (font (type::label));
                g.drawText ("No plugins are quarantined. Crashes and timeouts during isolated probing or live loading appear here automatically.",
                            emptyBox.reduced (12, 0), juce::Justification::centredLeft, true);
            }
            for (const auto& card : quarantineCards)
            {
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (card.bounds.toFloat(), size::radiusSmall);
                g.setColour (colour::danger.withAlpha (0.75f));
                g.drawRoundedRectangle (card.bounds.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
                auto area = card.bounds.reduced (12, 8);
                auto head = area.removeFromTop (20);
                drawStatusPill (g, head.removeFromRight (92).withSizeKeepingCentre (88, 18), "Quarantined", "quarantined");
                g.setColour (colour::text);
                g.setFont (font (type::label, Weight::semibold));
                g.drawText (card.row.name + "  (" + card.row.format + ")", head, juce::Justification::centredLeft, true);
                g.setColour (colour::danger);
                g.setFont (font (type::caption));
                g.drawText (card.row.outcomeText, area.removeFromTop (20), juce::Justification::centredLeft, true);
                g.setColour (colour::textFaint);
                g.setFont (monoFont (type::caption - 0.5f));
                g.drawText (card.row.path, area.removeFromTop (18), juce::Justification::centredLeft, true);
            }

            if (! retainedBounds.isEmpty() && ! retainedBlockedEntries.empty())
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText ("RETAINED SAFETY RECORDS (REMOVED FROM CATALOG)", padX, retainedBounds.getY() - 18, innerW, 16, juce::Justification::centredLeft);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (retainedBounds.toFloat(), size::radiusSmall);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (retainedBounds.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
                for (int i = 0; i < static_cast<int> (retainedBlockedEntries.size()); ++i)
                {
                    const auto& pe = retainedBlockedEntries[static_cast<size_t> (i)];
                    auto row = juce::Rectangle<int> (retainedBounds.getX() + 10, retainedBounds.getY() + 6 + i * 40,
                                                     retainedBounds.getWidth() - 20, 38);
                    if (i > 0)
                    {
                        g.setColour (colour::hairline);
                        g.fillRect (row.getX(), row.getY() - 2, row.getWidth(), 1);
                    }
                    const auto label = pe.quarantined ? juce::String ("Retained block") : juce::String ("Retained disabled");
                    drawStatusPill (g, row.removeFromRight (114).withSizeKeepingCentre (110, 18), label, pe.quarantined ? "quarantined" : "disabled");
                    const auto name = juce::File (pe.path).getFileNameWithoutExtension();
                    const auto reason = pe.quarantined
                                            ? (pe.quarantineDetail.isNotEmpty() ? pe.quarantineDetail : engine::quarantineReasonLabel (pe.quarantineReason))
                                            : juce::String ("Disabled by user (block persists if restored and rescanned).");
                    g.setColour (colour::text);
                    g.setFont (font (type::caption, Weight::semibold));
                    g.drawText (name + "  -  " + reason, row.removeFromTop (18), juce::Justification::centredLeft, true);
                    g.setColour (colour::textFaint);
                    g.setFont (monoFont (type::caption - 0.5f));
                    g.drawText (pe.path, row, juce::Justification::centredLeft, true);
                }
            }

            const auto& hist = studio.pluginPolicy().removalHistory();
            if (! historyBounds.isEmpty() && ! hist.empty())
            {
                g.setColour (colour::textDim);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText ("LOCAL REMOVAL HISTORY", padX, historyBounds.getY() - 18, innerW, 16, juce::Justification::centredLeft);
                g.setColour (colour::canvas);
                g.fillRoundedRectangle (historyBounds.toFloat(), size::radiusSmall);
                g.setColour (colour::hairline);
                g.drawRoundedRectangle (historyBounds.toFloat().reduced (0.5f), size::radiusSmall, 1.0f);
                const int shownHist = std::min (static_cast<int> (hist.size()), 8);
                for (int i = 0; i < shownHist; ++i)
                {
                    const auto& rec = hist[static_cast<size_t> (i)];
                    auto row = juce::Rectangle<int> (historyBounds.getX() + 10, historyBounds.getY() + 6 + i * 36,
                                                     historyBounds.getWidth() - 20, 34);
                    if (i > 0)
                    {
                        g.setColour (colour::hairline);
                        g.fillRect (row.getX(), row.getY() - 2, row.getWidth(), 1);
                    }
                    drawStatusPill (g, row.removeFromRight (92).withSizeKeepingCentre (88, 18), rec.result,
                                    rec.result == "succeeded" || rec.result == "absent" ? "ready"
                                    : rec.result == "blocked" || rec.result == "failed" ? "failed"
                                                                                        : "disabled");
                    g.setColour (colour::text);
                    g.setFont (font (type::caption, Weight::medium));
                    g.drawText (rec.timestampUtc.substring (0, 19) + "  |  " + rec.action + "  |  " + rec.name + " (" + rec.format + ")",
                                row.removeFromTop (16), juce::Justification::centredLeft, true);
                    g.setColour (colour::textDim);
                    g.setFont (font (type::caption - 0.5f));
                    g.drawText (rec.detail, row, juce::Justification::centredLeft, true);
                }
            }
        }
    }

    void ThirdPartyPluginsPage::resized()
    {
        (void) layout (getWidth());
    }
}
