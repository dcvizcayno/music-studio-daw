#pragma once

#include "../Studio.h"
#include "../ui/Widgets.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace ms::app
{
    /** Dedicated Third-party plugins management page inside Setup (ADR-0149).
        Four sub-views: Plugins, Scan & Paths, Collections, Quarantine & Recovery.
        Reuses Studio's PluginCatalog, PluginPolicy, SetupSettings plugin folders,
        and BrowserLibrary stars/tags ("plugin:<path>"). Built-in "Mr " plugins are
        never managed, hidden, disabled, or quarantined here. */
    class ThirdPartyPluginsPage final : public juce::Component,
                                        private Studio::Listener
    {
    public:
        enum class SubTab { plugins = 0, scan = 1, collections = 2, quarantine = 3 };

        ThirdPartyPluginsPage (Studio& studio, juce::PropertiesFile& props, std::function<void()> foldersChanged);
        ~ThirdPartyPluginsPage() override;

        void setSubTab (SubTab tab);
        void refresh();

        /** Computes layout height for SetupWindow's Viewport at `width` (supports 760..1400). */
        int layout (int width);

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;

        /** Selects a plugin row by path (used by screenshots and UI review). */
        void selectPluginByPath (const juce::String& path);

        std::function<void()> onNeedsLayout;

    private:
        struct RowModel
        {
            juce::String path;
            juce::String stableId;
            juce::String name;
            juce::String vendor;
            juce::String version;
            juce::String format;
            juce::String category;
            juce::String lastScannedUtc;
            juce::String outcomeText;
            juce::String statusKey;     ///< ready, hidden, disabled, quarantined, failed, missing, unsupported
            juce::String statusLabel;
            juce::StringArray collections;
            bool instrument = false;
            bool starred = false;
            bool hidden = false;
            bool disabled = false;
            bool quarantined = false;
            bool unsupported = false;
            bool missing = false;
            bool presentInCatalog = false;
        };

        class PluginListComponent;
        class CollectionMembersComponent;

        void pluginsChanged() override { refresh(); }
        void libraryChanged() override { refresh(); }
        void projectChanged() override { refresh(); }

        void rebuildRows();
        void syncFilterMenus();
        void syncInspector();
        void syncQuarantineView();
        void syncCollectionsView();
        void syncScanPathsView();
        void addCustomPluginFolder();
        void removeCustomPluginFolder (int index);
        void createCollection();
        void renameSelectedCollection();
        void deleteSelectedCollection();
        void copyPluginDetails (const RowModel&);
        void showRemoveMenu (const RowModel& row, juce::Component* targetComponent, bool includeRowActions);
        void showRemovalConfirmation (engine::PluginRemovalAction action, const engine::PluginRemovalEligibility& elig);
        void executeConfirmedRemoval (engine::PluginRemovalAction action, const engine::PluginRemovalEligibility& prechecked);
        void reconcilePendingUninstall();
        [[nodiscard]] const RowModel* selectedRow() const;

        Studio& studio;
        juce::PropertiesFile& props;
        std::function<void()> onFoldersChanged;

        SubTab activeTab = SubTab::plugins;
        ui::Segmented subTabs { { { "Plugins", {}, "Browse, filter, star, hide, disable and inspect scanned plugins" },
                                  { "Scan & Paths", {}, "Standard and custom folders, format support and cache controls" },
                                  { "Collections", {}, "Virtual groups for Browser filtering without moving files on disk" },
                                  { "Quarantine", {}, "Crash/timeout recovery, isolated retesting and Safe Song Recovery" } } };

        // Top scan controls
        juce::TextButton scanNewBtn { "Scan new & changed" };
        juce::TextButton fullRescanBtn { "Full rescan" };
        juce::TextButton stopScanBtn { "Stop scan" };
        juce::Label scanStatusLabel;
        juce::ToggleButton sandboxToggle { "Isolate third-party plugins in sandbox process (crash protection)" };

        // Sub-tab 0: Plugins
        juce::TextEditor searchBox;
        juce::ComboBox formatFilter, typeFilter, statusFilter, collectionFilter;
        std::unique_ptr<PluginListComponent> pluginList;
        juce::Component inspectorBox;
        juce::Label inspTitle, inspSub, inspMeta;
        juce::ToggleButton flagHidden { "Hide from Browser & Picker" };
        juce::ToggleButton flagDisabled { "Disable (block loading)" };
        juce::ToggleButton flagQuarantined { "Quarantined" };
        juce::TextButton inspCollectionsBtn { "Collections..." };
        juce::TextButton inspRetestBtn { "Retest in isolation" };
        juce::TextButton inspRevealBtn { "Reveal" };
        juce::TextButton inspCopyBtn { "Copy details" };
        juce::TextButton inspRemoveBtn { "Remove..." };

        // Inline banner for post-uninstall reconciliation or catalog-sync retry
        juce::String bannerText;
        juce::StringArray pendingUninstallPaths;
        bool bannerIsCatalogSyncRetry = false;
        juce::TextButton bannerActionBtn { "Check again" };
        juce::TextButton bannerDismissBtn { "Dismiss" };
        juce::Rectangle<int> bannerBounds;

        // Sub-tab 1: Scan & Paths
        juce::ToggleButton startupScanToggle { "Scan new and changed plugins on startup" };
        juce::TextButton addFolderBtn { "Add a plugin folder..." };
        juce::TextButton resetCacheBtn { "Reset scan cache" };
        struct CustomFolderRow
        {
            juce::String path;
            bool connected = false;
            std::unique_ptr<juce::TextButton> scanBtn;
            std::unique_ptr<juce::TextButton> removeBtn;
        };
        std::vector<CustomFolderRow> customFolderRows;

        // Sub-tab 2: Collections
        juce::ComboBox activeCollectionBox;
        juce::TextEditor newCollectionBox;
        juce::TextButton addCollectionBtn { "Add" };
        juce::TextButton renameCollectionBtn { "Rename..." };
        juce::TextButton deleteCollectionBtn { "Delete" };
        std::unique_ptr<CollectionMembersComponent> collectionMembers;

        // Sub-tab 3: Quarantine & Recovery
        juce::TextButton toggleSafeModeBtn { "Enable third-party plugins" };
        struct QuarantineCard
        {
            RowModel row;
            std::unique_ptr<juce::TextButton> retestBtn;
            std::unique_ptr<juce::TextButton> restoreBtn;
            std::unique_ptr<juce::TextButton> keepBtn;
            std::unique_ptr<juce::TextButton> copyBtn;
            std::unique_ptr<juce::TextButton> removeBtn;
            juce::Rectangle<int> bounds;
        };
        std::vector<QuarantineCard> quarantineCards;
        std::vector<engine::PluginPolicyEntry> retainedBlockedEntries;
        juce::Rectangle<int> retainedBounds, historyBounds;

        std::vector<RowModel> allRows;
        std::vector<RowModel> filteredRows;
        juce::String selectedPathKey;
        juce::String activeCollectionName;
        int cachedHeight = 560;
        juce::Rectangle<int> scanCapsBounds, stdFoldersBounds, customFoldersBounds, safeCardBounds;
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThirdPartyPluginsPage)
    };
}
