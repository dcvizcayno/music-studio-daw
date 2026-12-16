#pragma once

#include "../Theme.h"
#include "../ThemeManager.h"
#include "../ui/Widgets.h"

#include <ms/model/Palette.h>
#include <ms/model/ThemeCodec.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ms::app
{
    /** Interactive, accessible Import Review dialog for single `.mrtheme.json`, `.mrthemes.json`
        packs, and legacy reference files (ADR-0196). Uses 100% `ms::ui::colour::*` tokens and a
        scrollable `juce::Viewport` for large packs. Enforces the failed-pack safe-by-default rule
        (all entries default to Skip until the user explicitly selects the valid subset) and requires
        an explicit confirmation checkbox whenever `Replace (overwrite)` is chosen. */
    class ImportReviewDialog final : public juce::Component
    {
    public:
        explicit ImportReviewDialog (ThemeManager::ImportPlan plan);
        ~ImportReviewDialog() override;

        std::function<void (ThemeManager::ImportPlan)> onConfirm;
        std::function<void()> onCancel;

        [[nodiscard]] const ThemeManager::ImportPlan& currentPlan() const noexcept { return plan; }
        [[nodiscard]] bool isFailedPackSafeguardActive() const noexcept { return plan.failedPackDefaultSkipped; }
        [[nodiscard]] int selectedImportCount() const noexcept;
        [[nodiscard]] bool hasUnconfirmedReplace() const noexcept;
        [[nodiscard]] bool canConfirmImport() const noexcept;

        /** Explicitly opts into the valid subset of a failed pack (zero invalid entries imported). */
        int selectValidSubset();
        /** Resets all entries to Skip. */
        void skipAll();
        /** Updates one row's decision safely (validates legal actions for that row's conflict kind). */
        bool setItemAction (size_t index, ThemeManager::ImportPlanItem::Action action, bool confirmReplace = false);
        /** Invokes `onConfirm` with the edited plan when `canConfirmImport()` is true. */
        void confirmImport();

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;
        void lookAndFeelChanged() override;

        static constexpr int defaultWidth = 760, defaultHeight = 560;

    private:
        struct Row;
        struct RowList;

        void rebuildRows();
        void syncFooterState();

        ThemeManager::ImportPlan plan;
        juce::Viewport viewport;
        std::unique_ptr<RowList> rowList;
        juce::TextButton selectValidSubsetBtn { "Select Valid Subset" };
        juce::TextButton skipAllBtn { "Skip All" };
        juce::TextButton cancelBtn { "Cancel" };
        juce::TextButton confirmBtn { "Import 0 Look(s)" };
        juce::Rectangle<int> headerRect, failedPackBannerRect, footerRect;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ImportReviewDialog)
    };

    /** Theme Manager embedded inside Setup -> Appearance (ADR-0097, ADR-0195, ADR-0196).
        Supports 14 factory Looks + 250+ external JSON Looks with responsive wrapping,
        filters, search, Make Your Own (2/5-code), Advanced 39-token + style editor
        (local undo/redo, per-field reset, original-vs-edited diff, explicit repair preview),
        reversible 15-second Live Preview, Import/Export/Share preview, optional Publish
        confirmed Look, Reduced Motion toggle, and the 48 Instrument Icons + 9 family legend. */
    class LooksView final : public juce::Component,
                            public juce::SettableTooltipClient,
                            public juce::FileDragAndDropTarget,
                            private ThemeManager::Listener
    {
    public:
        explicit LooksView (ThemeManager* manager = nullptr, juce::PropertiesFile* settings = nullptr);
        ~LooksView() override;

        /** Legacy callback hooks kept compatible for tests/embedded callers. */
        std::function<void (const juce::String& lookId)> onUseLook;
        std::function<void (const juce::String& name, const juce::String& codes)> onSaveLook;
        std::function<void()> onRemoveLook;
        /** Notifies SetupWindow viewport when vertical content height changes. */
        std::function<void()> onNeedsLayout;

        /** Lays out the entire page at `width` and returns required vertical height (for SetupWindow viewport). */
        int layout (int width);
        void refresh();

        [[nodiscard]] bool hasUnsavedDraft() const noexcept { return draftDirty; }
        [[nodiscard]] bool isPreviewActive() const noexcept;
        /** Saves the active draft if valid; returns true on success. */
        bool saveCurrentDraft (bool alsoApply = false);
        /** Discards unsaved draft edits and reverts any active Live Preview. */
        void discardDraftAndRevertPreview();
        /** Reverts any active Live Preview without touching the local draft. */
        void revertActivePreview();

        /** Fills the "Make your own" fields (screenshots and tests). */
        void setDraft (const juce::String& name, const juce::String& codes);
        /** Starts editing an existing Look by ID (built-in creates an editable user copy draft). */
        void beginEditingLook (const std::string& id);
        /** The five codes the draft works out to, canvas, panel, control, text, signal; empty when invalid. */
        [[nodiscard]] juce::String draftCodes() const;

        /** Programmatic helper for tests & ImportReviewDialog: applies a per-entry review decision safely. */
        static bool applyImportReviewDecision (ThemeManager::ImportPlan& plan,
                                               size_t itemIndex,
                                               ThemeManager::ImportPlanItem::Action action,
                                               bool confirmReplace = false);

        /** Inline Dirty-Draft External-Edit Conflict Bar inspection & actions (ADR-0196). */
        [[nodiscard]] bool hasExternalConflict() const noexcept { return externalConflictActive; }
        [[nodiscard]] const model::theme::ThemeDocument& currentDraft() const noexcept { return draftDoc; }
        [[nodiscard]] std::optional<model::theme::ThemeDocument> pendingExternalTheme() const { return pendingExternalDoc; }
        [[nodiscard]] std::vector<std::string> compareExternalConflictDiff() const;
        void showExternalConflictCompareDialog();
        /** Loads the external disk version into the draft (clears conflict bar, preserves undo stack). */
        bool resolveExternalConflictReload();
        /** Saves the local unsaved draft under a fresh `user.<uuid>` ID (preserves external file & local edits). */
        ThemeManager::OperationResult resolveExternalConflictSaveLocalAsNew();
        /** Dismisses the conflict bar and suppresses repeat prompts for that exact external file hash. */
        bool resolveExternalConflictKeepLocal();

        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void lookAndFeelChanged() override;

        // Drag-and-drop import of .mrtheme.json / .mrthemes.json
        bool isInterestedInFileDrag (const juce::StringArray& files) override;
        void filesDropped (const juce::StringArray& files, int x, int y) override;

        static constexpr int width = 980, height = 960;

    private:
        enum class Filter { all, builtIn, myLooks, imported, favorites, issues };
        enum class TokenGroup { surfaces, controlStates, lines, text, signal, grid, meters, bands };

        struct TokenRow;

        void themeChanged (const ThemeManager::CatalogSnapshot&) override;
        void externalActiveThemeModified (const std::string& id,
                                          const model::theme::ThemeDocument& updated,
                                          const std::string& fileHash) override;

        void rebuildFilteredList();
        void syncSelectedActionButtons();
        void syncDraftControlsFromModel();
        void syncTokenRows();
        void pushDraftUndoState();
        void draftUndo();
        void draftRedo();
        void updateDraftFromMakeYourOwn();
        void updateDraftValidation();
        void applyDraftToLivePreview();
        void triggerRepairPreview();
        void openImportDialog();
        void handleImportFile (const juce::File& file);
        void showImportReviewDialog (ThemeManager::ImportPlan plan);
        void exportSelectedLook();
        void exportPackDialog();
        void showSharePreviewDialog();
        void renameSelectedLook();
        void trashSelectedLook();
        void choosePublishFolder();
        void showCardContextMenu (const ThemeManager::CatalogEntry& entry);

        [[nodiscard]] juce::Rectangle<int> cardArea (size_t filteredIndex) const;
        [[nodiscard]] juce::Rectangle<int> iconCell (size_t index) const;
        void paintCard (juce::Graphics&, const ThemeManager::CatalogEntry&, juce::Rectangle<int>, bool selected, bool active) const;
        void paintDraftSampleStrip (juce::Graphics&, juce::Rectangle<int>, const model::theme::ThemeDocument&) const;
        [[nodiscard]] const ThemeManager::CatalogEntry* selectedEntry() const;
        [[nodiscard]] std::vector<const char*> tokensForGroup (TokenGroup g) const;

        ThemeManager* manager = nullptr;
        juce::PropertiesFile* appSettings = nullptr;
        ThemeManager::CatalogSnapshot snap;
        std::vector<ThemeManager::CatalogEntry> filtered;
        Filter currentFilter = Filter::all;
        TokenGroup currentTokenGroup = TokenGroup::surfaces;
        std::string selectedId;
        int hoveredCard = -1;
        int gridColumns = 4;
        int iconColumns = 16;
        static constexpr int cardHeight = 82, iconSize = 34;

        // Top toolbar & global controls
        ui::PillSwitch reducedMotionSwitch { "Reduced motion: On", "Reduced motion: Off", ui::colour::accent };
        juce::TextButton undoApplyButton { "Undo Apply" };
        juce::TextButton resetAppearanceButton { "Reset Appearance" };
        juce::TextButton rescanButton { "Rescan" };
        juce::TextButton openFolderButton { "Open Themes Folder" };
        juce::TextButton importButton { "Import..." };
        juce::TextButton exportPackButton { "Export Pack..." };
        juce::TextButton newLookButton { "New Look" };

        // Preview recovery bar controls (visible during Live Preview)
        juce::TextButton keepPreviewButton { "Keep & Apply" };
        juce::TextButton revertPreviewButton { "Revert (Esc)" };

        // Legacy repair banner button
        juce::TextButton repairLegacyButton { "Repair Legacy Look" };

        // Inline dirty-draft external-edit conflict bar controls (ADR-0196)
        juce::TextButton conflictCompareBtn { "Compare" };
        juce::TextButton conflictReloadBtn { "Reload External" };
        juce::TextButton conflictSaveAsNewBtn { "Save Local As New" };
        juce::TextButton conflictKeepLocalBtn { "Keep Local" };

        // Filter & search bar
        ui::Segmented filterBar { {
            { "All", {}, "All available Looks" },
            { "Built-in", {}, "14 read-only factory Looks" },
            { "My Looks", {}, "Looks you created or duplicated" },
            { "Imported", {}, "Looks imported from JSON files or packs" },
            { "Favorites", {}, "Starred Looks" },
            { "Issues", {}, "Files with validation or contrast problems" }
        } };
        juce::TextEditor searchField;

        // Selected Look management actions
        juce::TextButton applyBtn { "Apply" };
        juce::TextButton previewBtn { "Preview (15s)" };
        juce::TextButton editBtn { "Edit" };
        juce::TextButton duplicateBtn { "Duplicate" };
        juce::TextButton renameBtn { "Rename" };
        juce::TextButton favoriteBtn { "Favorite" };
        juce::TextButton exportBtn { "Export..." };
        juce::TextButton shareBtn { "Share Preview..." };
        juce::TextButton revealBtn { "Reveal File" };
        juce::TextButton restorePrevBtn { "Restore Previous" };
        juce::TextButton trashBtn { "Move to Trash" };
        juce::TextButton undoTrashBtn { "Undo Trash" };

        // Draft Editor (Make Your Own + Advanced 39-token & style editor)
        juce::TextEditor nameField, coloursField, descriptionField, creatorField, tagsField;
        ui::PillSwitch darkSwitch { "Dark", "Light", ui::colour::accent };
        ui::PillSwitch editorialSwitch { "Editorial Headings", "Standard Headings", ui::colour::accent };
        ui::PillSwitch glowSwitch { "Glow On", "Glow Off", ui::colour::accent };
        juce::Slider radiusSlider, radiusSmallSlider;
        ui::Segmented tokenGroupBar { {
            { "Surfaces", {}, "Canvas, panel, raised" },
            { "Controls", {}, "Control, hover, down" },
            { "Lines", {}, "Hairline, line, strong" },
            { "Text", {}, "Text, dim, faint" },
            { "Signal", {}, "Accent, playhead, status" },
            { "Grid", {}, "Grid & piano rows" },
            { "Meters", {}, "Meter colours & track" },
            { "Bands", {}, "onContent & band 1-7" }
        } };
        juce::OwnedArray<TokenRow> tokenRows;

        juce::TextButton draftUndoBtn { "Undo" };
        juce::TextButton draftRedoBtn { "Redo" };
        juce::TextButton draftResetAllBtn { "Reset All" };
        juce::TextButton draftRepairBtn { "Repair Preview" };
        juce::TextButton draftPreviewBtn { "Live Preview (15s)" };
        juce::TextButton saveButton { "Save" };
        juce::TextButton saveAndApplyButton { "Save & Apply" };
        juce::TextButton saveAsButton { "Save As New..." };
        juce::TextButton discardDraftButton { "Discard" };

        // Publish confirmed Look controls (opt-in, off by default)
        ui::PillSwitch publishSwitch { "Publish Confirmed Look: On", "Publish Confirmed Look: Off", ui::colour::success };
        juce::TextButton publishFolderBtn { "Choose Exchange Folder..." };
        juce::TextButton stopPublishBtn { "Stop Publishing" };

        // Draft state
        model::theme::ThemeDocument draftDoc;
        model::theme::ThemeDocument draftOriginal;
        std::string draftExpectedFileHash;
        bool draftIsNew = true;
        bool draftDirty = false;
        bool suppressDraftCallbacks = false;
        model::theme::ContrastReport draftContrast;
        std::vector<model::theme::FieldError> draftErrors;
        std::optional<model::palette::Result> makeYourOwnResult;
        std::vector<model::theme::ThemeDocument> undoStack, redoStack;
        juce::String statusBanner;

        // Pending external-edit conflict state (when active theme changes on disk while draft is dirty)
        bool externalConflictActive = false;
        std::optional<model::theme::ThemeDocument> pendingExternalDoc;
        std::string pendingExternalHash;

        // Cached layout rects
        juce::Rectangle<int> headerRect, previewBarRect, conflictBarRect, legacyBannerRect, filterRect, cardsArea, actionBarRect;
        juce::Rectangle<int> editorCardRect, sampleStripRect, tokenEditorRect, publishCardRect, iconsArea;
        std::unique_ptr<juce::FileChooser> fileChooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LooksView)
    };
}
