#pragma once

#include "../AssistantConnectionsStore.h"
#include "../Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace ms::app
{
    /** Shared Co-Producer AI Connections editor (ADR-0168).
        Used identically from both Co-Producer -> Settings and Setup -> Co-Producer, and
        instantiated directly in headless UI tests. Never exposes stored or environment secrets,
        never silently overwrites a manually entered model ID, and guards every background refresh
        or test with (profileId, draftRevision, requestGen) cancellation tokens. */
    class AiConnectionsDialog final : public juce::Component,
                                      private juce::ListBoxModel
    {
    public:
        struct Callbacks
        {
            std::function<void()> onSaved;
            std::function<void()> onClosed;
        };

        AiConnectionsDialog (AssistantConnectionsStore& store,
                             Callbacks callbacks = {},
                             std::shared_ptr<assistant::HttpTransport> customTransport = {},
                             bool allowLoopbackCloudForTests = false);
        ~AiConnectionsDialog() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void lookAndFeelChanged() override;

        /** Configures a clean, secret-free preview state for automated screenshots. */
        void previewForScreenshot (bool localPreset);

        // Programmatic test & automation helpers (no modal loops required).
        void selectProfileById (const juce::String& profileId);
        void selectProvider (assistant::ProviderKind);
        void setProfileNameText (const juce::String& name);
        void setBaseUrlText (const juce::String& url);
        void setAllowRemote (bool allow);
        void setManualModelText (const juce::String& modelId);
        [[nodiscard]] juce::String manualModelText() const;
        void setModelSearchText (const juce::String& query);
        [[nodiscard]] int filteredModelRowCount() const;
        void selectModelRow (int row);
        void populateCatalogForTest (const assistant::ModelCatalogResult& result);
        void setDiagnosticsVisible (bool show);

        void triggerRefreshModels();
        void triggerTestConnection();
        void triggerTestModelAndTools();
        void triggerStopOperation();
        bool saveProfile (bool activate);
        void cancelDialog();

        [[nodiscard]] bool isBusy() const noexcept { return operationRunning; }
        [[nodiscard]] juce::String statusSummaryText() const { return lastStatusSummary; }
        [[nodiscard]] juce::String errorDetailText() const { return errorDetailsEditor.getText(); }
        [[nodiscard]] juce::String safeDiagnosticsText() const;
        [[nodiscard]] assistant::ConnectionProfile currentDraft() const;

        [[nodiscard]] juce::ListBox& modelListComponent() noexcept { return modelList; }
        [[nodiscard]] juce::TextEditor& modelSearchComponent() noexcept { return modelSearchEditor; }
        [[nodiscard]] juce::TextEditor& manualModelComponent() noexcept { return manualModelEditor; }
        [[nodiscard]] juce::TextButton& saveButtonComponent() noexcept { return saveAndUseButton; }
        [[nodiscard]] juce::TextButton& cancelButtonComponent() noexcept { return cancelButton; }

    private:
        // juce::ListBoxModel
        int getNumRows() override;
        void paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
        void selectedRowsChanged (int lastRowSelected) override;
        void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
        void returnKeyPressed (int lastRowSelected) override;

        struct FormContent;

        void loadFromStore (const juce::String& preferredProfileId = {});
        void loadProfileIntoEditor (const assistant::ConnectionProfile&);
        void switchProviderTab (assistant::ProviderKind);
        void syncDraftFromUi();
        void markDraftEdited();
        void updateFilteredModels();
        void updateStatusAndReadouts();
        void updateCredentialUi();
        void updateFooterButtons();
        void layoutForm();
        void styleAllControls();
        void cancelInFlightOperations();
        [[nodiscard]] juce::String effectiveSecretForDraft (const assistant::ConnectionProfile&) const;
        [[nodiscard]] SecretUpdateMode secretModeForSave() const;

        void createNewProfile();
        void duplicateCurrentProfile();
        void deleteCurrentProfile();
        void setCurrentAsDefault();
        void removeCurrentCredential();

        AssistantConnectionsStore& store;
        Callbacks callbacks;
        std::shared_ptr<assistant::HttpTransport> transport;
        bool allowLoopbackCloud = false;

        ConnectionsState state;
        assistant::ConnectionProfile draft;
        std::map<assistant::ProviderKind, assistant::ConnectionProfile> providerDrafts;
        assistant::ModelCatalogCache catalogCache;
        assistant::ModelCatalogResult activeCatalog;
        std::vector<int> filteredModelIndices;

        bool isNewUnsavedProfile = false;
        bool replacingCredential = false;
        bool removingCredential = false;
        bool detailsExpanded = false;
        bool suppressUiEvents = false;
        bool operationRunning = false;

        uint64_t draftRevision = 1;
        uint64_t requestGen = 0;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
        std::shared_ptr<std::atomic<bool>> activeCancel;

        juce::String lastStatusSummary;
        juce::String lastRecoveryHint;
        assistant::VerificationStatus lastDisplayedStatus = assistant::VerificationStatus::unconfigured;
        assistant::DiagnosticsInfo lastDiagnostics;

        // Pinned header controls
        juce::ComboBox profileSelector;
        juce::TextButton newProfileButton { "New" };
        juce::TextButton duplicateProfileButton { "Duplicate" };
        juce::TextButton renameProfileButton { "Rename" };
        juce::TextButton deleteProfileButton { "Delete" };
        juce::TextButton setDefaultButton { "Set default" };
        juce::OwnedArray<juce::TextButton> providerTabs;

        // Scrollable form host
        juce::Viewport viewport;
        std::unique_ptr<FormContent> form;

        // Form controls (owned here, added as children of `form`)
        juce::TextEditor profileNameEditor;

        juce::TextEditor baseUrlEditor;
        juce::ToggleButton allowRemoteToggle { "Allow remote server (non-loopback)" };
        juce::Label destinationReadout;
        juce::Label pastedEndpointBanner;
        juce::TextButton useSuggestedUrlButton { "Use suggested base URL" };
        juce::HyperlinkButton providerKeyLink { "Get an API key", {} };

        juce::TextEditor apiKeyEditor;
        juce::Label credentialBadge;
        juce::ToggleButton sessionOnlyToggle { "Session only (cleared on exit)" };
        juce::TextButton replaceKeyButton { "Replace" };
        juce::TextButton removeKeyButton { "Remove key" };
        juce::Label originWarningLabel;

        juce::TextEditor manualModelEditor;
        juce::Label manualModelBadge;
        juce::TextEditor modelSearchEditor;
        juce::ListBox modelList;
        juce::Label modelSuggestionLabel;

        juce::ComboBox effortBox;
        juce::ComboBox thinkingBox;
        juce::TextEditor maxTokensEditor;
        juce::TextEditor timeoutEditor;
        juce::Label contextNoteLabel;
        juce::ToggleButton confirmRemovalsToggle { "Ask before the co-producer removes anything" };

        juce::Label statusPillLabel;
        juce::Label statusSummaryLabel;
        juce::Label recoveryHintLabel;
        juce::Label testDisclosureLabel;
        juce::TextButton toggleDetailsButton { "Show details" };
        juce::TextButton copyDiagnosticsButton { "Copy diagnostics" };
        juce::TextEditor errorDetailsEditor;

        // Pinned footer buttons
        juce::TextButton refreshModelsButton { "Refresh models" };
        juce::TextButton testConnectionButton { "Test connection" };
        juce::TextButton testModelToolsButton { "Test model & tools" };
        juce::TextButton stopOpButton { "Stop" };
        juce::TextButton cancelButton { "Cancel" };
        juce::TextButton saveButton { "Save" };
        juce::TextButton saveAndUseButton { "Save & use" };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AiConnectionsDialog)
    };
}
