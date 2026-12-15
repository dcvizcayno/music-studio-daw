#include "AiConnectionsDialog.h"

#include <algorithm>
#include <array>

namespace ms::app
{
    using namespace ui;
    namespace as = ms::assistant;

    namespace
    {
        constexpr std::array<as::ProviderKind, 6> kAllProviders = {
            as::ProviderKind::anthropic,
            as::ProviderKind::gemini,
            as::ProviderKind::ollama,
            as::ProviderKind::lmStudio,
            as::ProviderKind::llamaCpp,
            as::ProviderKind::openAiCompatible
        };

        juce::String shortTabLabel (as::ProviderKind p)
        {
            switch (p)
            {
                case as::ProviderKind::anthropic:        return "Claude";
                case as::ProviderKind::gemini:           return "Gemini";
                case as::ProviderKind::ollama:           return "Ollama";
                case as::ProviderKind::lmStudio:         return "LM Studio";
                case as::ProviderKind::llamaCpp:         return "llama.cpp";
                case as::ProviderKind::openAiCompatible: return "OpenAI-compat";
            }
            return "Claude";
        }

        int providerIndex (as::ProviderKind p)
        {
            for (size_t i = 0; i < kAllProviders.size(); ++i)
                if (kAllProviders[i] == p)
                    return static_cast<int> (i);
            return 0;
        }

        juce::Colour statusColourFor (as::VerificationStatus s)
        {
            switch (s)
            {
                case as::VerificationStatus::toolsVerified: return colour::success;
                case as::VerificationStatus::reachable:
                case as::VerificationStatus::modelsListed:
                case as::VerificationStatus::configured:    return colour::accent;
                case as::VerificationStatus::textOnly:      return colour::warning;
                case as::VerificationStatus::failed:        return colour::danger;
                case as::VerificationStatus::unconfigured:  return colour::textDim;
            }
            return colour::textDim;
        }

        juce::Colour credentialColourFor (as::CredentialSource src)
        {
            switch (src)
            {
                case as::CredentialSource::stored:
                case as::CredentialSource::environment: return colour::success;
                case as::CredentialSource::sessionOnly: return colour::accent;
                case as::CredentialSource::notRequired: return colour::textDim;
                case as::CredentialSource::missing:     return colour::warning;
            }
            return colour::textDim;
        }

        juce::String appVersionString()
        {
           #ifdef MS_VERSION_STRING
            return MS_VERSION_STRING;
           #else
            return "0.10";
           #endif
        }

        void styleEditor (juce::TextEditor& e)
        {
            e.setFont (font (type::label));
            e.setColour (juce::TextEditor::backgroundColourId, colour::control);
            e.setColour (juce::TextEditor::textColourId, colour::text);
            e.setColour (juce::TextEditor::outlineColourId, colour::line);
            e.setColour (juce::TextEditor::focusedOutlineColourId, colour::accent);
            e.setColour (juce::TextEditor::highlightColourId, colour::accentSoft);
            e.setColour (juce::TextEditor::highlightedTextColourId, colour::text);
            e.setIndents (6, 4);
        }

        void styleSecondaryButton (juce::TextButton& b)
        {
            b.setColour (juce::TextButton::buttonColourId, colour::control);
            b.setColour (juce::TextButton::buttonOnColourId, colour::accentSoft);
            b.setColour (juce::TextButton::textColourOffId, colour::text);
            b.setColour (juce::TextButton::textColourOnId, colour::text);
        }

        void stylePrimaryButton (juce::TextButton& b)
        {
            b.setColour (juce::TextButton::buttonColourId, colour::accent);
            b.setColour (juce::TextButton::buttonOnColourId, colour::accent);
            b.setColour (juce::TextButton::textColourOffId, colour::onAccent);
            b.setColour (juce::TextButton::textColourOnId, colour::onAccent);
        }

        void stylePillLabel (juce::Label& l, juce::Colour accent)
        {
            l.setFont (font (type::caption, Weight::semibold));
            l.setJustificationType (juce::Justification::centred);
            l.setColour (juce::Label::backgroundColourId, accent.withAlpha (0.18f));
            l.setColour (juce::Label::outlineColourId, accent.withAlpha (0.55f));
            l.setColour (juce::Label::textColourId, colour::text);
        }

        void styleReadoutLabel (juce::Label& l, juce::Colour c)
        {
            l.setFont (font (type::caption));
            l.setJustificationType (juce::Justification::centredLeft);
            l.setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
            l.setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
            l.setColour (juce::Label::textColourId, c);
        }
    }

    // ------------------------------------------------------------------------- scrollable form canvas
    struct AiConnectionsDialog::FormContent final : public juce::Component
    {
        struct SectionHeader
        {
            juce::String title;
            int y = 0;
        };

        struct FieldLabel
        {
            juce::String text;
            juce::Rectangle<int> bounds;
        };

        std::vector<SectionHeader> sections;
        std::vector<FieldLabel> fieldLabels;

        void paint (juce::Graphics& g) override
        {
            g.fillAll (colour::panel);
            for (const auto& sec : sections)
            {
                g.setColour (colour::hairline);
                g.fillRect (space::md, sec.y, getWidth() - space::md * 2, 1);
                g.setColour (colour::textDim);
                g.setFont (font (type::caption, Weight::semibold));
                g.drawText (sec.title.toUpperCase(),
                            juce::Rectangle<int> (space::md, sec.y + 4, getWidth() - space::md * 2, 16),
                            juce::Justification::centredLeft);
            }

            g.setColour (colour::textDim);
            g.setFont (font (type::label));
            for (const auto& lbl : fieldLabels)
                g.drawText (lbl.text, lbl.bounds, juce::Justification::centredLeft);
        }
    };

    // ------------------------------------------------------------------------- AiConnectionsDialog
    AiConnectionsDialog::AiConnectionsDialog (AssistantConnectionsStore& st,
                                              Callbacks cb,
                                              std::shared_ptr<as::HttpTransport> customTransport,
                                              bool allowLoopbackCloudForTests)
        : store (st),
          callbacks (std::move (cb)),
          transport (std::move (customTransport)),
          allowLoopbackCloud (allowLoopbackCloudForTests),
          form (std::make_unique<FormContent>())
    {
        setTitle ("Co-Producer AI Connections");
        setDescription ("Manage named AI provider profiles, discover or type model IDs, and test connections");

        // Header controls
        profileSelector.setTitle ("Connection profile");
        profileSelector.onChange = [this]
        {
            if (suppressUiEvents)
                return;
            const int idx = profileSelector.getSelectedItemIndex();
            if (idx >= 0 && static_cast<size_t> (idx) < state.profiles.size())
            {
                isNewUnsavedProfile = false;
                loadProfileIntoEditor (state.profiles[static_cast<size_t> (idx)]);
            }
        };
        addAndMakeVisible (profileSelector);

        newProfileButton.setTooltip ("Create a new named connection profile");
        newProfileButton.onClick = [this] { createNewProfile(); };
        duplicateProfileButton.setTooltip ("Duplicate this profile without copying stored secrets");
        duplicateProfileButton.onClick = [this] { duplicateCurrentProfile(); };
        renameProfileButton.setTooltip ("Focus the profile name field to rename this profile");
        renameProfileButton.onClick = [this]
        {
            profileNameEditor.grabKeyboardFocus();
            profileNameEditor.selectAll();
        };
        deleteProfileButton.setTooltip ("Delete this profile (with confirmation if active)");
        deleteProfileButton.onClick = [this] { deleteCurrentProfile(); };
        setDefaultButton.setTooltip ("Use this profile as the default Co-Producer connection");
        setDefaultButton.onClick = [this] { setCurrentAsDefault(); };

        for (auto* b : { &newProfileButton, &duplicateProfileButton, &renameProfileButton, &deleteProfileButton, &setDefaultButton })
            addAndMakeVisible (b);

        for (auto pk : kAllProviders)
        {
            auto* tab = providerTabs.add (new juce::TextButton (shortTabLabel (pk)));
            tab->setClickingTogglesState (false);
            tab->setTooltip ("Configure " + as::providerDisplayName (pk));
            tab->onClick = [this, pk] { switchProviderTab (pk); };
            addAndMakeVisible (tab);
        }

        // Scrollable form body
        viewport.setViewedComponent (form.get(), false);
        viewport.setScrollBarsShown (true, false);
        viewport.setScrollBarThickness (10);
        addAndMakeVisible (viewport);

        profileNameEditor.setTitle ("Profile name");
        profileNameEditor.setTextToShowWhenEmpty ("e.g. Claude Studio, Local Qwen, Studio Server", colour::textFaint);
        profileNameEditor.onTextChange = [this] { markDraftEdited(); };
        form->addAndMakeVisible (profileNameEditor);

        // Server controls
        baseUrlEditor.setTitle ("Server base URL");
        baseUrlEditor.setTextToShowWhenEmpty ("http://127.0.0.1:11434/v1", colour::textFaint);
        baseUrlEditor.onTextChange = [this]
        {
            markDraftEdited();
            updateStatusAndReadouts();
            layoutForm();
        };
        form->addAndMakeVisible (baseUrlEditor);

        allowRemoteToggle.onClick = [this]
        {
            markDraftEdited();
            updateStatusAndReadouts();
        };
        form->addAndMakeVisible (allowRemoteToggle);

        destinationReadout.setInterceptsMouseClicks (false, false);
        form->addAndMakeVisible (destinationReadout);

        pastedEndpointBanner.setInterceptsMouseClicks (false, false);
        form->addChildComponent (pastedEndpointBanner);

        useSuggestedUrlButton.onClick = [this]
        {
            const auto suggested = as::ConnectionService::detectPastedEndpoint (draft.provider, baseUrlEditor.getText().trim());
            if (suggested.isNotEmpty())
            {
                baseUrlEditor.setText (suggested, true);
                markDraftEdited();
                updateStatusAndReadouts();
                layoutForm();
            }
        };
        form->addChildComponent (useSuggestedUrlButton);

        providerKeyLink.setFont (font (type::caption), false, juce::Justification::centredLeft);
        form->addChildComponent (providerKeyLink);

        // Credential controls
        apiKeyEditor.setTitle ("API key");
        apiKeyEditor.setPasswordCharacter (static_cast<juce::juce_wchar> (0x2022));
        apiKeyEditor.onTextChange = [this]
        {
            if (suppressUiEvents)
                return;
            if (apiKeyEditor.getText().isNotEmpty())
                removingCredential = false;
            markDraftEdited();
            updateCredentialUi();
            updateStatusAndReadouts();
        };
        form->addAndMakeVisible (apiKeyEditor);

        credentialBadge.setInterceptsMouseClicks (false, false);
        form->addAndMakeVisible (credentialBadge);

        sessionOnlyToggle.setTooltip ("Keep this API key only in memory for this session; never write it to disk");
        sessionOnlyToggle.onClick = [this]
        {
            markDraftEdited();
            updateCredentialUi();
        };
        form->addAndMakeVisible (sessionOnlyToggle);

        replaceKeyButton.setTooltip ("Clear the field to enter a replacement API key");
        replaceKeyButton.onClick = [this]
        {
            replacingCredential = true;
            removingCredential = false;
            apiKeyEditor.clear();
            apiKeyEditor.grabKeyboardFocus();
            updateCredentialUi();
        };
        form->addAndMakeVisible (replaceKeyButton);

        removeKeyButton.setTooltip ("Remove the stored or session API key for this profile only");
        removeKeyButton.onClick = [this] { removeCurrentCredential(); };
        form->addAndMakeVisible (removeKeyButton);

        originWarningLabel.setInterceptsMouseClicks (false, false);
        form->addChildComponent (originWarningLabel);

        // Model controls (manual entry ALWAYS visible + searchable browse list)
        manualModelEditor.setTitle ("Enter model ID manually");
        manualModelEditor.setTextToShowWhenEmpty ("Type or paste any exact model ID (e.g. claude-sonnet-5-5, gemini-4-neon, studio/voice:v2)", colour::textFaint);
        manualModelEditor.onTextChange = [this]
        {
            if (suppressUiEvents)
                return;
            markDraftEdited();
            updateStatusAndReadouts();
        };
        form->addAndMakeVisible (manualModelEditor);

        manualModelBadge.setInterceptsMouseClicks (false, false);
        form->addAndMakeVisible (manualModelBadge);

        modelSearchEditor.setTitle ("Search discovered models");
        modelSearchEditor.setTextToShowWhenEmpty ("Filter discovered models by ID or name...", colour::textFaint);
        modelSearchEditor.onTextChange = [this] { updateFilteredModels(); };
        form->addAndMakeVisible (modelSearchEditor);

        modelList.setModel (this);
        modelList.setRowHeight (26);
        modelList.setOutlineThickness (1);
        modelList.setMultipleSelectionEnabled (false);
        modelList.setWantsKeyboardFocus (true);
        modelList.setTitle ("Browse models");
        form->addAndMakeVisible (modelList);

        modelSuggestionLabel.setInterceptsMouseClicks (false, false);
        form->addAndMakeVisible (modelSuggestionLabel);

        // Advanced options (all default to "Provider default")
        effortBox.addItemList ({ "Provider default", "Quick (low)", "Balanced (medium)", "Thorough (high)" }, 1);
        effortBox.setSelectedItemIndex (0, juce::dontSendNotification);
        effortBox.onChange = [this] { markDraftEdited(); };
        form->addChildComponent (effortBox);

        thinkingBox.addItemList ({ "Provider default", "Low", "Medium", "High", "Extra high" }, 1);
        thinkingBox.setSelectedItemIndex (0, juce::dontSendNotification);
        thinkingBox.onChange = [this] { markDraftEdited(); };
        form->addChildComponent (thinkingBox);

        maxTokensEditor.setTitle ("Max output tokens");
        maxTokensEditor.setInputRestrictions (6, "0123456789");
        maxTokensEditor.setTextToShowWhenEmpty ("Provider default", colour::textFaint);
        maxTokensEditor.onTextChange = [this] { markDraftEdited(); };
        form->addAndMakeVisible (maxTokensEditor);

        timeoutEditor.setTitle ("Timeout seconds");
        timeoutEditor.setInputRestrictions (4, "0123456789");
        timeoutEditor.setTextToShowWhenEmpty ("Provider default", colour::textFaint);
        timeoutEditor.onTextChange = [this] { markDraftEdited(); };
        form->addAndMakeVisible (timeoutEditor);

        contextNoteLabel.setInterceptsMouseClicks (false, false);
        form->addAndMakeVisible (contextNoteLabel);

        confirmRemovalsToggle.setToggleState (store.option ("confirmRemovals", true), juce::dontSendNotification);
        form->addAndMakeVisible (confirmRemovalsToggle);

        // Status & Diagnostics
        statusPillLabel.setInterceptsMouseClicks (false, false);
        form->addAndMakeVisible (statusPillLabel);

        statusSummaryLabel.setInterceptsMouseClicks (false, false);
        form->addAndMakeVisible (statusSummaryLabel);

        recoveryHintLabel.setInterceptsMouseClicks (false, false);
        form->addAndMakeVisible (recoveryHintLabel);

        testDisclosureLabel.setInterceptsMouseClicks (false, false);
        testDisclosureLabel.setText ("Tests send only a small synthetic ping (no song data or chat history). Cloud providers may charge small token fees.",
                                     juce::dontSendNotification);
        form->addAndMakeVisible (testDisclosureLabel);

        toggleDetailsButton.onClick = [this]
        {
            setDiagnosticsVisible (! detailsExpanded);
        };
        form->addAndMakeVisible (toggleDetailsButton);

        copyDiagnosticsButton.setTooltip ("Copy safe diagnostic metadata (never includes API keys, hosts, file paths, or song data)");
        copyDiagnosticsButton.onClick = [this]
        {
            juce::SystemClipboard::copyTextToClipboard (safeDiagnosticsText());
            recoveryHintLabel.setText ("Copied safe diagnostics to clipboard (no credentials, hosts, or song data).",
                                       juce::dontSendNotification);
        };
        form->addAndMakeVisible (copyDiagnosticsButton);

        errorDetailsEditor.setMultiLine (true, true);
        errorDetailsEditor.setReadOnly (true);
        errorDetailsEditor.setScrollbarsShown (true);
        errorDetailsEditor.setTitle ("Error details");
        form->addChildComponent (errorDetailsEditor);

        // Footer buttons
        refreshModelsButton.setTooltip ("Fetch available model IDs from this provider without changing your typed model ID");
        refreshModelsButton.onClick = [this] { triggerRefreshModels(); };
        testConnectionButton.setTooltip ("Verify endpoint reachability and credentials with a lightweight metadata request");
        testConnectionButton.onClick = [this] { triggerTestConnection(); };
        testModelToolsButton.setTooltip ("Run a synthetic generation + mock ping_tool check (sends zero song data; may incur tiny cloud token cost)");
        testModelToolsButton.onClick = [this] { triggerTestModelAndTools(); };
        stopOpButton.setTooltip ("Cancel the running network check");
        stopOpButton.onClick = [this] { triggerStopOperation(); };
        cancelButton.onClick = [this] { cancelDialog(); };
        saveButton.setTooltip ("Save this profile without changing which profile is active");
        saveButton.onClick = [this]
        {
            if (saveProfile (false))
            {
                if (callbacks.onSaved) callbacks.onSaved();
                if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                    w->exitModalState (1);
                if (callbacks.onClosed) callbacks.onClosed();
            }
        };
        saveAndUseButton.setTooltip ("Save this profile and make it active for Co-Producer");
        saveAndUseButton.onClick = [this]
        {
            if (saveProfile (true))
            {
                if (callbacks.onSaved) callbacks.onSaved();
                if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                    w->exitModalState (1);
                if (callbacks.onClosed) callbacks.onClosed();
            }
        };

        for (auto* b : { &refreshModelsButton, &testConnectionButton, &testModelToolsButton,
                         &stopOpButton, &cancelButton, &saveButton, &saveAndUseButton })
            addAndMakeVisible (b);

        styleAllControls();
        loadFromStore();
        setSize (760, 620);
    }

    AiConnectionsDialog::~AiConnectionsDialog()
    {
        alive->store (false);
        cancelInFlightOperations();
        modelList.setModel (nullptr);
    }

    void AiConnectionsDialog::lookAndFeelChanged()
    {
        styleAllControls();
        repaint();
    }

    void AiConnectionsDialog::styleAllControls()
    {
        for (auto* b : { &newProfileButton, &duplicateProfileButton, &renameProfileButton,
                         &deleteProfileButton, &setDefaultButton, &useSuggestedUrlButton,
                         &replaceKeyButton, &removeKeyButton, &toggleDetailsButton,
                         &copyDiagnosticsButton, &refreshModelsButton, &testConnectionButton,
                         &testModelToolsButton, &stopOpButton, &cancelButton, &saveButton })
            styleSecondaryButton (*b);

        stylePrimaryButton (saveAndUseButton);

        for (auto* e : { &profileNameEditor, &baseUrlEditor, &apiKeyEditor, &manualModelEditor,
                         &modelSearchEditor, &maxTokensEditor, &timeoutEditor, &errorDetailsEditor })
            styleEditor (*e);

        styleReadoutLabel (destinationReadout, colour::textDim);
        styleReadoutLabel (pastedEndpointBanner, colour::warning);
        styleReadoutLabel (originWarningLabel, colour::warning);
        styleReadoutLabel (modelSuggestionLabel, colour::textDim);
        styleReadoutLabel (contextNoteLabel, colour::textFaint);
        styleReadoutLabel (statusSummaryLabel, colour::text);
        styleReadoutLabel (recoveryHintLabel, colour::textDim);
        styleReadoutLabel (testDisclosureLabel, colour::textFaint);

        modelList.setColour (juce::ListBox::backgroundColourId, colour::raised);
        modelList.setColour (juce::ListBox::outlineColourId, colour::line);

        for (int i = 0; i < providerTabs.size(); ++i)
        {
            const bool active = i == providerIndex (draft.provider);
            auto* t = providerTabs[i];
            t->setColour (juce::TextButton::buttonColourId, active ? colour::accentSoft : colour::control);
            t->setColour (juce::TextButton::textColourOffId, active ? colour::text : colour::textDim);
        }
    }

    void AiConnectionsDialog::loadFromStore (const juce::String& preferredProfileId)
    {
        suppressUiEvents = true;
        state = store.load();
        confirmRemovalsToggle.setToggleState (state.confirmRemovals, juce::dontSendNotification);

        profileSelector.clear (juce::dontSendNotification);
        int selectedIdx = 0;
        const juce::String targetId = preferredProfileId.isNotEmpty()
                                    ? preferredProfileId
                                    : (state.activeProfileId.isNotEmpty() ? state.activeProfileId : state.defaultProfileId);

        for (size_t i = 0; i < state.profiles.size(); ++i)
        {
            const auto& p = state.profiles[i];
            juce::String label = p.name;
            if (p.id == state.activeProfileId)
                label << "  (Active)";
            else if (p.id == state.defaultProfileId)
                label << "  (Default)";
            profileSelector.addItem (label, static_cast<int> (i) + 1);
            if (p.id == targetId)
                selectedIdx = static_cast<int> (i);
        }

        if (! state.profiles.empty())
        {
            profileSelector.setSelectedItemIndex (selectedIdx, juce::dontSendNotification);
            suppressUiEvents = false;
            loadProfileIntoEditor (state.profiles[static_cast<size_t> (selectedIdx)]);
        }
        else
        {
            suppressUiEvents = false;
            createNewProfile();
        }
    }

    void AiConnectionsDialog::loadProfileIntoEditor (const as::ConnectionProfile& profile)
    {
        cancelInFlightOperations();
        suppressUiEvents = true;
        draft = profile;
        providerDrafts.clear();
        providerDrafts[draft.provider] = draft;
        replacingCredential = false;
        removingCredential = false;
        ++draftRevision;

        profileNameEditor.setText (draft.name, false);
        baseUrlEditor.setText (draft.baseUrl, false);
        allowRemoteToggle.setToggleState (draft.allowRemote, juce::dontSendNotification);
        manualModelEditor.setText (draft.modelId, false);
        apiKeyEditor.clear();
        sessionOnlyToggle.setToggleState (draft.sessionOnlyCredential, juce::dontSendNotification);

        // Claude effort
        int effortIdx = 0;
        if (draft.effort == "low") effortIdx = 1;
        else if (draft.effort == "medium") effortIdx = 2;
        else if (draft.effort == "high") effortIdx = 3;
        effortBox.setSelectedItemIndex (effortIdx, juce::dontSendNotification);

        // Gemini thinking
        int thinkIdx = 0;
        if (draft.thinkingLevel == "low") thinkIdx = 1;
        else if (draft.thinkingLevel == "medium") thinkIdx = 2;
        else if (draft.thinkingLevel == "high") thinkIdx = 3;
        else if (draft.thinkingLevel == "xhigh") thinkIdx = 4;
        thinkingBox.setSelectedItemIndex (thinkIdx, juce::dontSendNotification);

        maxTokensEditor.setText (draft.maxOutputTokens > 0 ? juce::String (draft.maxOutputTokens) : juce::String(), false);
        timeoutEditor.setText (draft.timeoutSeconds > 0 ? juce::String (draft.timeoutSeconds) : juce::String(), false);

        // Restore cached catalog for this provider/endpoint/credRevision if available
        const auto cacheKey = as::ModelCatalogCache::cacheKeyFor (draft, store.credentialRevision());
        if (auto cached = catalogCache.get (cacheKey))
            activeCatalog = *cached;
        else
            activeCatalog = {};

        // Restore runtime verification state if available
        if (auto ver = store.verification (draft.id))
        {
            draft.verification = *ver;
            lastDisplayedStatus = ver->status;
            lastStatusSummary = ver->summary;
            lastRecoveryHint = ver->recoveryHint;
            errorDetailsEditor.setText (ver->detail, false);
        }
        else
        {
            const auto cred = store.resolveCredential (draft);
            const auto val = as::ConnectionService::validateDraft (draft, cred.secret, allowLoopbackCloud);
            lastDisplayedStatus = val.valid ? as::VerificationStatus::configured : as::VerificationStatus::unconfigured;
            lastStatusSummary = val.valid ? "Configured (not yet tested in this session)." : val.error;
            lastRecoveryHint = val.valid ? "Run Test connection or Test model & tools to verify." : val.recoveryHint;
            errorDetailsEditor.clear();
        }

        lastDiagnostics = {};
        lastDiagnostics.appVersion = appVersionString();
        lastDiagnostics.provider = draft.provider;
        lastDiagnostics.operation = "validate";

        suppressUiEvents = false;
        styleAllControls();
        updateCredentialUi();
        updateFilteredModels();
        updateStatusAndReadouts();
        updateFooterButtons();
        layoutForm();
        repaint();
    }

    void AiConnectionsDialog::switchProviderTab (as::ProviderKind newProvider)
    {
        if (draft.provider == newProvider)
            return;

        syncDraftFromUi();
        providerDrafts[draft.provider] = draft;
        cancelInFlightOperations();

        suppressUiEvents = true;
        if (auto it = providerDrafts.find (newProvider); it != providerDrafts.end())
        {
            draft = it->second;
        }
        else
        {
            auto next = as::ConnectionProfile::makeDefault (newProvider, draft.id, profileNameEditor.getText().trim());
            next.secretKeyRef = draft.secretKeyRef;
            draft = next;
        }
        ++draftRevision;

        baseUrlEditor.setText (draft.baseUrl, false);
        allowRemoteToggle.setToggleState (draft.allowRemote, juce::dontSendNotification);
        manualModelEditor.setText (draft.modelId, false);
        apiKeyEditor.clear();
        replacingCredential = false;
        removingCredential = false;

        int effortIdx = 0;
        if (draft.effort == "low") effortIdx = 1;
        else if (draft.effort == "medium") effortIdx = 2;
        else if (draft.effort == "high") effortIdx = 3;
        effortBox.setSelectedItemIndex (effortIdx, juce::dontSendNotification);

        int thinkIdx = 0;
        if (draft.thinkingLevel == "low") thinkIdx = 1;
        else if (draft.thinkingLevel == "medium") thinkIdx = 2;
        else if (draft.thinkingLevel == "high") thinkIdx = 3;
        else if (draft.thinkingLevel == "xhigh") thinkIdx = 4;
        thinkingBox.setSelectedItemIndex (thinkIdx, juce::dontSendNotification);

        maxTokensEditor.setText (draft.maxOutputTokens > 0 ? juce::String (draft.maxOutputTokens) : juce::String(), false);
        timeoutEditor.setText (draft.timeoutSeconds > 0 ? juce::String (draft.timeoutSeconds) : juce::String(), false);

        const auto cacheKey = as::ModelCatalogCache::cacheKeyFor (draft, store.credentialRevision());
        if (auto cached = catalogCache.get (cacheKey))
            activeCatalog = *cached;
        else
            activeCatalog = {};

        suppressUiEvents = false;
        styleAllControls();
        updateCredentialUi();
        updateFilteredModels();
        updateStatusAndReadouts();
        updateFooterButtons();
        layoutForm();
        repaint();
    }

    void AiConnectionsDialog::syncDraftFromUi()
    {
        draft.name = profileNameEditor.getText().trim();
        if (draft.name.isEmpty())
            draft.name = as::providerDisplayName (draft.provider);

        if (as::isNativeCloudProvider (draft.provider))
        {
            if (! allowLoopbackCloud || baseUrlEditor.getText().trim().isEmpty())
                draft.baseUrl = as::defaultBaseUrlFor (draft.provider);
            else
                draft.baseUrl = baseUrlEditor.getText().trim();
            draft.allowRemote = true;
        }
        else
        {
            draft.baseUrl = baseUrlEditor.getText().trim();
            draft.allowRemote = allowRemoteToggle.getToggleState();
        }

        draft.modelId = manualModelEditor.getText().trim();
        draft.sessionOnlyCredential = sessionOnlyToggle.getToggleState();

        switch (effortBox.getSelectedItemIndex())
        {
            case 1: draft.effort = "low"; break;
            case 2: draft.effort = "medium"; break;
            case 3: draft.effort = "high"; break;
            default: draft.effort.clear(); break;
        }

        switch (thinkingBox.getSelectedItemIndex())
        {
            case 1: draft.thinkingLevel = "low"; break;
            case 2: draft.thinkingLevel = "medium"; break;
            case 3: draft.thinkingLevel = "high"; break;
            case 4: draft.thinkingLevel = "xhigh"; break;
            default: draft.thinkingLevel.clear(); break;
        }

        draft.maxOutputTokens = juce::jmax (0, maxTokensEditor.getText().trim().getIntValue());
        draft.timeoutSeconds = juce::jmax (0, timeoutEditor.getText().trim().getIntValue());
    }

    void AiConnectionsDialog::markDraftEdited()
    {
        if (suppressUiEvents)
            return;
        ++draftRevision;
        syncDraftFromUi();
        if (operationRunning)
            cancelInFlightOperations();
        draft.verification.invalidate (false);
    }

    as::ConnectionProfile AiConnectionsDialog::currentDraft() const
    {
        auto copy = draft;
        copy.name = profileNameEditor.getText().trim();
        if (copy.name.isEmpty())
            copy.name = as::providerDisplayName (copy.provider);
        if (as::isNativeCloudProvider (copy.provider))
        {
            if (! allowLoopbackCloud || baseUrlEditor.getText().trim().isEmpty())
                copy.baseUrl = as::defaultBaseUrlFor (copy.provider);
            else
                copy.baseUrl = baseUrlEditor.getText().trim();
            copy.allowRemote = true;
        }
        else
        {
            copy.baseUrl = baseUrlEditor.getText().trim();
            copy.allowRemote = allowRemoteToggle.getToggleState();
        }
        copy.modelId = manualModelEditor.getText().trim();
        copy.sessionOnlyCredential = sessionOnlyToggle.getToggleState();
        copy.maxOutputTokens = juce::jmax (0, maxTokensEditor.getText().trim().getIntValue());
        copy.timeoutSeconds = juce::jmax (0, timeoutEditor.getText().trim().getIntValue());
        return copy;
    }

    juce::String AiConnectionsDialog::effectiveSecretForDraft (const as::ConnectionProfile& p) const
    {
        const auto typed = apiKeyEditor.getText().trim();
        if (typed.isNotEmpty())
            return typed;
        if (removingCredential)
        {
            // Stored/session key is being removed; env fallback still applies for native cloud providers.
            auto probe = p;
            probe.secretKeyRef.clear();
            probe.id = "__removed__";
            return store.resolveCredential (probe).secret;
        }
        return store.resolveCredential (p).secret;
    }

    SecretUpdateMode AiConnectionsDialog::secretModeForSave() const
    {
        const auto typed = apiKeyEditor.getText().trim();
        if (typed.isNotEmpty())
            return sessionOnlyToggle.getToggleState() ? SecretUpdateMode::sessionOnly : SecretUpdateMode::storeNew;
        if (removingCredential)
            return SecretUpdateMode::removeStored;
        return SecretUpdateMode::keepExisting;
    }

    void AiConnectionsDialog::updateCredentialUi()
    {
        const auto p = currentDraft();
        const auto typed = apiKeyEditor.getText().trim();
        const auto resolved = store.resolveCredential (p);

        as::CredentialSource effectiveSource = resolved.source;
        if (typed.isNotEmpty())
            effectiveSource = sessionOnlyToggle.getToggleState() ? as::CredentialSource::sessionOnly : as::CredentialSource::stored;
        else if (removingCredential)
            effectiveSource = resolved.hasEnvironmentSecret ? as::CredentialSource::environment
                            : (as::isNativeCloudProvider (p.provider) ? as::CredentialSource::missing : as::CredentialSource::notRequired);

        credentialBadge.setText (as::credentialSourceLabel (effectiveSource), juce::dontSendNotification);
        stylePillLabel (credentialBadge, credentialColourFor (effectiveSource));

        juce::String placeholder;
        if (replacingCredential)
            placeholder = "Enter new API key...";
        else if (effectiveSource == as::CredentialSource::environment)
            placeholder = "Using " + as::envVarNameFor (p.provider) + " from environment (leave blank to keep)";
        else if (effectiveSource == as::CredentialSource::stored && typed.isEmpty())
            placeholder = "Stored key saved (click Replace to change)";
        else if (effectiveSource == as::CredentialSource::sessionOnly && typed.isEmpty())
            placeholder = "Session key active in memory (cleared on exit)";
        else if (p.provider == as::ProviderKind::anthropic)
            placeholder = "sk-ant-...";
        else if (p.provider == as::ProviderKind::gemini)
            placeholder = "AIza...";
        else
            placeholder = "Optional bearer token (if your server requires one)";

        apiKeyEditor.setTextToShowWhenEmpty (placeholder, colour::textFaint);

        const bool canRemove = ! removingCredential && (resolved.hasStoredSecret || store.sessionKey (p.id).isNotEmpty());
        removeKeyButton.setEnabled (canRemove);
        replaceKeyButton.setEnabled (resolved.hasStoredSecret || store.sessionKey (p.id).isNotEmpty() || typed.isNotEmpty());

        const bool originChanged = as::ConnectionService::originChangedRequiresReauth (p, effectiveSecretForDraft (p)) && typed.isEmpty();
        originWarningLabel.setVisible (originChanged);
        if (originChanged)
            originWarningLabel.setText (juce::String::fromUTF8 ("Server origin changed \xe2\x80\x94 re-enter your API key (or Remove key) before sending credentials to this host."),
                                        juce::dontSendNotification);
    }

    void AiConnectionsDialog::updateFilteredModels()
    {
        filteredModelIndices.clear();
        const auto query = modelSearchEditor.getText().trim().toLowerCase();
        for (size_t i = 0; i < activeCatalog.models.size(); ++i)
        {
            const auto& m = activeCatalog.models[i];
            if (query.isEmpty()
                || m.id.toLowerCase().contains (query)
                || m.displayName.toLowerCase().contains (query)
                || m.rawId.toLowerCase().contains (query))
            {
                filteredModelIndices.push_back (static_cast<int> (i));
            }
        }
        modelList.updateContent();
        modelList.repaint();
    }

    void AiConnectionsDialog::updateStatusAndReadouts()
    {
        const auto p = currentDraft();
        const auto secret = effectiveSecretForDraft (p);
        const auto val = as::ConnectionService::validateDraft (p, secret, allowLoopbackCloud);

        // Destination readout
        if (as::isNativeCloudProvider (p.provider))
        {
            destinationReadout.setText ("Native cloud endpoint: " + val.sanitizedDestination + "  (song structure only, never audio)",
                                        juce::dontSendNotification);
            providerKeyLink.setVisible (true);
            if (p.provider == as::ProviderKind::anthropic)
            {
                providerKeyLink.setButtonText ("Get a key in the Anthropic Console");
                providerKeyLink.setURL (juce::URL ("https://console.anthropic.com/settings/keys"));
            }
            else
            {
                providerKeyLink.setButtonText ("Get a key in Google AI Studio");
                providerKeyLink.setURL (juce::URL ("https://aistudio.google.com/apikey"));
            }
            pastedEndpointBanner.setVisible (false);
            useSuggestedUrlButton.setVisible (false);
        }
        else
        {
            const juce::String scope = val.isRemoteDestination ? "remote server" : "local loopback (stays on this computer)";
            destinationReadout.setText ("Resolved destination: " + val.sanitizedDestination + juce::String::fromUTF8 ("  \xc2\xb7  ") + scope,
                                        juce::dontSendNotification);
            providerKeyLink.setVisible (false);
            const auto suggested = as::ConnectionService::detectPastedEndpoint (p.provider, p.baseUrl);
            const bool hasSuggestion = suggested.isNotEmpty() && suggested != p.baseUrl.trim();
            pastedEndpointBanner.setVisible (hasSuggestion);
            useSuggestedUrlButton.setVisible (hasSuggestion);
            if (hasSuggestion)
                pastedEndpointBanner.setText ("This looks like a full endpoint URL. Suggested base URL: " + suggested,
                                              juce::dontSendNotification);
        }

        // Manual model badge & non-destructive suggestion
        const auto typedModel = p.modelId.trim();
        if (typedModel.isEmpty())
        {
            manualModelBadge.setText ("Model ID required", juce::dontSendNotification);
            stylePillLabel (manualModelBadge, colour::warning);
            modelSuggestionLabel.setText ("Select a model below or type any exact model ID (example: "
                                          + as::defaultModelSuggestionFor (p.provider) + ").",
                                          juce::dontSendNotification);
            lastDiagnostics.modelStatus = "empty";
        }
        else if (const auto* listed = activeCatalog.findByExactId (typedModel, p.provider))
        {
            manualModelBadge.setText ("Listed", juce::dontSendNotification);
            stylePillLabel (manualModelBadge, colour::success);
            juce::String note = "Exact ID matched in discovered catalog";
            if (listed->contextLength > 0)
                note << juce::String::fromUTF8 ("  \xc2\xb7  context ") << listed->contextLength << " tokens";
            modelSuggestionLabel.setText (note, juce::dontSendNotification);
            lastDiagnostics.modelStatus = "listed";
        }
        else
        {
            manualModelBadge.setText (juce::String::fromUTF8 ("Not listed \xc2\xb7 Test manually"), juce::dontSendNotification);
            stylePillLabel (manualModelBadge, colour::accent);
            juce::String note = "Manual model ID preserved verbatim.";
            if (! activeCatalog.models.empty())
                note << " Discovered example: " << activeCatalog.models.front().id << " (click any row to switch).";
            else
                note << " You can save and run Test model & tools even when listing models is unavailable.";
            modelSuggestionLabel.setText (note, juce::dontSendNotification);
            lastDiagnostics.modelStatus = "manual_not_listed";
        }

        // Context / sizing note
        juce::String ctxText = "Advanced options default to Provider default (omitted from requests so newer models never fail on unsupported flags).";
        if (draft.verification.contextCapacityTokens > 0)
            ctxText = "Reported context capacity: " + juce::String (draft.verification.contextCapacityTokens) + " tokens. " + ctxText;
        contextNoteLabel.setText (ctxText, juce::dontSendNotification);

        // Status pill & summary
        statusPillLabel.setText (as::verificationStatusLabel (lastDisplayedStatus), juce::dontSendNotification);
        stylePillLabel (statusPillLabel, statusColourFor (lastDisplayedStatus));
        statusSummaryLabel.setText (lastStatusSummary.isNotEmpty() ? lastStatusSummary : val.error, juce::dontSendNotification);
        recoveryHintLabel.setText (lastRecoveryHint.isNotEmpty() ? lastRecoveryHint : val.recoveryHint, juce::dontSendNotification);
    }

    void AiConnectionsDialog::updateFooterButtons()
    {
        refreshModelsButton.setEnabled (! operationRunning);
        testConnectionButton.setEnabled (! operationRunning);
        testModelToolsButton.setEnabled (! operationRunning);
        stopOpButton.setEnabled (operationRunning);
        stopOpButton.setVisible (operationRunning);
        deleteProfileButton.setEnabled (state.profiles.size() > 1 || isNewUnsavedProfile);
    }

    void AiConnectionsDialog::cancelInFlightOperations()
    {
        if (activeCancel != nullptr)
            activeCancel->store (true);
        activeCancel.reset();
        operationRunning = false;
        ++requestGen;
        updateFooterButtons();
    }

    void AiConnectionsDialog::triggerStopOperation()
    {
        cancelInFlightOperations();
        lastStatusSummary = "Operation cancelled.";
        lastRecoveryHint = "Your profile draft and model ID were left unchanged.";
        updateStatusAndReadouts();
    }

    void AiConnectionsDialog::triggerRefreshModels()
    {
        syncDraftFromUi();
        cancelInFlightOperations();

        const auto profileSnapshot = currentDraft();
        const auto secret = effectiveSecretForDraft (profileSnapshot);
        const auto gen = ++requestGen;
        const auto rev = draftRevision;
        const auto profileId = profileSnapshot.id;
        const auto credRev = store.credentialRevision();

        auto cancel = std::make_shared<std::atomic<bool>> (false);
        activeCancel = cancel;
        operationRunning = true;
        lastStatusSummary = "Refreshing models from " + as::ConnectionService::sanitizedDestination (profileSnapshot) + "...";
        lastRecoveryHint = "Your typed model ID will not be overwritten.";
        updateStatusAndReadouts();
        updateFooterButtons();

        auto tr = transport;
        auto allowLoopback = allowLoopbackCloud;
        juce::Thread::launch ([safe = juce::Component::SafePointer<AiConnectionsDialog> (this),
                               aliveFlag = alive,
                               cancel,
                               profileSnapshot,
                               secret,
                               tr,
                               allowLoopback,
                               gen,
                               rev,
                               profileId,
                               credRev]
        {
            auto result = as::ConnectionService::refreshModels (profileSnapshot, secret, *cancel, tr.get(),
                                                                as::ConnectionService::defaultMaxPages, allowLoopback);
            juce::MessageManager::callAsync ([safe, aliveFlag, cancel, result = std::move (result),
                                              profileSnapshot, gen, rev, profileId, credRev]
            {
                auto* d = safe.getComponent();
                if (d == nullptr || ! aliveFlag->load())
                    return;
                // Stale-response guard: ignore if profile, draft revision, or request generation moved on.
                if (d->requestGen != gen || d->draftRevision != rev || d->draft.id != profileId || cancel->load())
                    return;

                d->operationRunning = false;
                d->activeCancel.reset();

                // NEVER overwrite manualModelEditor text!
                if (result.ok || ! result.models.empty())
                {
                    d->activeCatalog = result;
                    d->catalogCache.store (as::ModelCatalogCache::cacheKeyFor (profileSnapshot, credRev), result);
                    d->lastDisplayedStatus = as::VerificationStatus::modelsListed;
                }
                else
                {
                    d->activeCatalog.models.clear();
                    d->lastDisplayedStatus = as::VerificationStatus::failed;
                }

                d->lastStatusSummary = result.summary;
                d->lastRecoveryHint = result.recoveryHint;
                d->errorDetailsEditor.setText (result.detail, false);

                d->lastDiagnostics.appVersion = appVersionString();
                d->lastDiagnostics.provider = profileSnapshot.provider;
                d->lastDiagnostics.operation = "refresh_models";
                d->lastDiagnostics.httpStatus = result.httpStatus;
                d->lastDiagnostics.errorKind = result.errorKind;
                d->lastDiagnostics.elapsedMs = result.elapsedMs;
                d->lastDiagnostics.tlsVerified = result.errorKind != as::CatalogErrorKind::tlsError;

                d->updateFilteredModels();
                d->updateStatusAndReadouts();
                d->updateFooterButtons();
                d->layoutForm();
            });
        });
    }

    void AiConnectionsDialog::triggerTestConnection()
    {
        syncDraftFromUi();
        cancelInFlightOperations();

        const auto profileSnapshot = currentDraft();
        const auto secret = effectiveSecretForDraft (profileSnapshot);
        const auto gen = ++requestGen;
        const auto rev = draftRevision;
        const auto profileId = profileSnapshot.id;

        auto cancel = std::make_shared<std::atomic<bool>> (false);
        activeCancel = cancel;
        operationRunning = true;
        lastStatusSummary = "Testing connection to " + as::ConnectionService::sanitizedDestination (profileSnapshot) + "...";
        lastRecoveryHint = "Metadata check only (no song data or generation).";
        updateStatusAndReadouts();
        updateFooterButtons();

        auto tr = transport;
        auto allowLoopback = allowLoopbackCloud;
        juce::Thread::launch ([safe = juce::Component::SafePointer<AiConnectionsDialog> (this),
                               aliveFlag = alive,
                               cancel,
                               profileSnapshot,
                               secret,
                               tr,
                               allowLoopback,
                               gen,
                               rev,
                               profileId]
        {
            auto result = as::ConnectionService::testConnection (profileSnapshot, secret, *cancel, tr.get(), allowLoopback);
            juce::MessageManager::callAsync ([safe, aliveFlag, cancel, result = std::move (result),
                                              profileSnapshot, gen, rev, profileId]
            {
                auto* d = safe.getComponent();
                if (d == nullptr || ! aliveFlag->load())
                    return;
                if (d->requestGen != gen || d->draftRevision != rev || d->draft.id != profileId || cancel->load())
                    return;

                d->operationRunning = false;
                d->activeCancel.reset();

                d->lastDisplayedStatus = result.reachable ? as::VerificationStatus::reachable : as::VerificationStatus::failed;
                d->lastStatusSummary = result.summary;
                d->lastRecoveryHint = result.recoveryHint;
                d->errorDetailsEditor.setText (result.detail, false);

                as::VerificationState vs;
                vs.status = d->lastDisplayedStatus;
                vs.reachable = result.reachable;
                vs.authenticatedVerified = result.authenticatedVerified;
                vs.verifiedEndpoint = result.destination;
                vs.summary = result.summary;
                vs.detail = result.detail;
                vs.recoveryHint = result.recoveryHint;
                vs.httpStatus = result.httpStatus;
                vs.elapsedMs = result.elapsedMs;
                d->draft.verification = vs;
                if (! d->isNewUnsavedProfile)
                    d->store.setVerification (profileId, vs);

                d->lastDiagnostics.appVersion = appVersionString();
                d->lastDiagnostics.provider = profileSnapshot.provider;
                d->lastDiagnostics.operation = "test_connection";
                d->lastDiagnostics.httpStatus = result.httpStatus;
                d->lastDiagnostics.errorKind = result.errorKind;
                d->lastDiagnostics.elapsedMs = result.elapsedMs;
                d->lastDiagnostics.tlsVerified = result.errorKind != as::CatalogErrorKind::tlsError;

                d->updateStatusAndReadouts();
                d->updateFooterButtons();
            });
        });
    }

    void AiConnectionsDialog::triggerTestModelAndTools()
    {
        syncDraftFromUi();
        cancelInFlightOperations();

        const auto profileSnapshot = currentDraft();
        const auto secret = effectiveSecretForDraft (profileSnapshot);
        const auto gen = ++requestGen;
        const auto rev = draftRevision;
        const auto profileId = profileSnapshot.id;

        auto cancel = std::make_shared<std::atomic<bool>> (false);
        activeCancel = cancel;
        operationRunning = true;
        lastStatusSummary = "Testing model \"" + profileSnapshot.modelId + "\" with synthetic ping_tool...";
        lastRecoveryHint = "Synthetic probe only: zero song data or live tools are touched.";
        updateStatusAndReadouts();
        updateFooterButtons();

        auto allowLoopback = allowLoopbackCloud;
        juce::Thread::launch ([safe = juce::Component::SafePointer<AiConnectionsDialog> (this),
                               aliveFlag = alive,
                               cancel,
                               profileSnapshot,
                               secret,
                               allowLoopback,
                               gen,
                               rev,
                               profileId]
        {
            auto result = as::ConnectionService::testModelAndTools (profileSnapshot, secret, *cancel, allowLoopback);
            juce::MessageManager::callAsync ([safe, aliveFlag, cancel, result = std::move (result),
                                              profileSnapshot, gen, rev, profileId]
            {
                auto* d = safe.getComponent();
                if (d == nullptr || ! aliveFlag->load())
                    return;
                if (d->requestGen != gen || d->draftRevision != rev || d->draft.id != profileId || cancel->load())
                    return;

                d->operationRunning = false;
                d->activeCancel.reset();

                d->lastDisplayedStatus = result.status;
                d->lastStatusSummary = result.summary;
                d->lastRecoveryHint = result.recoveryHint;
                d->errorDetailsEditor.setText (result.detail, false);

                as::VerificationState vs;
                vs.status = result.status;
                vs.reachable = result.generationOk;
                vs.authenticatedVerified = result.generationOk;
                vs.generationOk = result.generationOk;
                vs.streamingOk = result.streamingOk;
                vs.toolsOk = result.toolsOk;
                vs.verifiedModelId = profileSnapshot.modelId;
                vs.verifiedEndpoint = as::ConnectionService::sanitizedDestination (profileSnapshot);
                vs.summary = result.summary;
                vs.detail = result.detail;
                vs.recoveryHint = result.recoveryHint;
                vs.httpStatus = result.httpStatus;
                vs.elapsedMs = result.elapsedMs;
                d->draft.verification = vs;
                if (! d->isNewUnsavedProfile)
                    d->store.setVerification (profileId, vs);

                d->lastDiagnostics.appVersion = appVersionString();
                d->lastDiagnostics.provider = profileSnapshot.provider;
                d->lastDiagnostics.operation = "test_model_tools";
                d->lastDiagnostics.httpStatus = result.httpStatus;
                d->lastDiagnostics.errorKind = result.status == as::VerificationStatus::failed
                                             ? as::CatalogErrorKind::serverError
                                             : as::CatalogErrorKind::none;
                d->lastDiagnostics.elapsedMs = result.elapsedMs;
                d->lastDiagnostics.tlsVerified = true;

                d->updateStatusAndReadouts();
                d->updateFooterButtons();
            });
        });
    }

    bool AiConnectionsDialog::saveProfile (bool activate)
    {
        syncDraftFromUi();
        auto toSave = currentDraft();
        const auto typedSecret = apiKeyEditor.getText().trim();
        const auto mode = secretModeForSave();

        // Validate draft before persisting (never allow invalid URL or missing model ID to save silently)
        const auto effectiveSecret = effectiveSecretForDraft (toSave);
        const auto val = as::ConnectionService::validateDraft (toSave, effectiveSecret, allowLoopbackCloud);
        if (! val.valid)
        {
            // Allow saving a native cloud profile without a key ONLY if not activating? No — keep clear error.
            // Exception: allow removing a stored key explicitly without blocking.
            const bool allowMissingCloudKeyOnRemove = (mode == SecretUpdateMode::removeStored && as::isNativeCloudProvider (toSave.provider));
            if (! allowMissingCloudKeyOnRemove)
            {
                lastDisplayedStatus = as::VerificationStatus::failed;
                lastStatusSummary = val.error;
                lastRecoveryHint = val.recoveryHint;
                updateStatusAndReadouts();
                return false;
            }
        }

        const auto res = store.upsertProfile (toSave, mode, typedSecret, activate, false);
        if (res.failed())
        {
            lastDisplayedStatus = as::VerificationStatus::failed;
            lastStatusSummary = res.getErrorMessage();
            lastRecoveryHint = "Your unsaved edits are preserved here. Check disk permissions and try saving again.";
            updateStatusAndReadouts();
            return false;
        }

        const auto optRes = store.setOption ("confirmRemovals", confirmRemovalsToggle.getToggleState());
        if (optRes.failed())
        {
            lastStatusSummary = optRes.getErrorMessage();
            updateStatusAndReadouts();
        }

        if (draft.verification.status != as::VerificationStatus::unconfigured)
            store.setVerification (toSave.id, draft.verification);

        isNewUnsavedProfile = false;
        replacingCredential = false;
        removingCredential = false;
        apiKeyEditor.clear();

        loadFromStore (toSave.id);
        return true;
    }

    void AiConnectionsDialog::cancelDialog()
    {
        cancelInFlightOperations();
        if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
            w->exitModalState (0);
        if (callbacks.onClosed)
            callbacks.onClosed();
    }

    void AiConnectionsDialog::createNewProfile()
    {
        cancelInFlightOperations();
        isNewUnsavedProfile = true;
        auto fresh = as::ConnectionProfile::makeDefault (draft.provider,
                                                         "profile_" + juce::Uuid().toString().substring (0, 8),
                                                         as::providerDisplayName (draft.provider) + " Profile");
        fresh.secretKeyRef = "profile_" + fresh.id + "_key";
        loadProfileIntoEditor (fresh);
        profileNameEditor.grabKeyboardFocus();
        profileNameEditor.selectAll();
    }

    void AiConnectionsDialog::duplicateCurrentProfile()
    {
        if (isNewUnsavedProfile)
        {
            lastStatusSummary = "Save this new profile before duplicating it.";
            updateStatusAndReadouts();
            return;
        }
        juce::String createdId;
        const auto res = store.duplicateProfile (draft.id, draft.name + " Copy", &createdId);
        if (res.failed())
        {
            lastDisplayedStatus = as::VerificationStatus::failed;
            lastStatusSummary = res.getErrorMessage();
            updateStatusAndReadouts();
            return;
        }
        loadFromStore (createdId);
        lastStatusSummary = "Duplicated profile without copying secrets. Enter a credential if required.";
        updateStatusAndReadouts();
    }

    void AiConnectionsDialog::deleteCurrentProfile()
    {
        if (isNewUnsavedProfile)
        {
            isNewUnsavedProfile = false;
            loadFromStore();
            return;
        }

        const auto idToDelete = draft.id;
        const bool isActive = (idToDelete == state.activeProfileId);
        juce::String replacementId;
        for (const auto& p : state.profiles)
            if (p.id != idToDelete)
            {
                replacementId = p.id;
                break;
            }

        const auto doDelete = [this, idToDelete, replacementId]
        {
            const auto res = store.deleteProfile (idToDelete, replacementId);
            if (res.failed())
            {
                lastDisplayedStatus = as::VerificationStatus::failed;
                lastStatusSummary = res.getErrorMessage();
                updateStatusAndReadouts();
                return;
            }
            loadFromStore (replacementId);
            if (callbacks.onSaved) callbacks.onSaved();
        };

        if (isActive && isShowing())
        {
            const juce::String msg = replacementId.isNotEmpty()
                ? "Delete active profile \"" + draft.name + "\"? Co-Producer will switch to another saved profile."
                : "Delete active profile \"" + draft.name + "\"? Co-Producer will become disconnected.";
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon,
                                                "Delete active connection profile",
                                                msg,
                                                "Delete",
                                                "Cancel",
                                                this,
                                                juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<AiConnectionsDialog> (this),
                                                                                      idToDelete, replacementId] (int r)
                                                {
                                                    if (r == 1)
                                                        if (auto* d = safe.getComponent())
                                                        {
                                                            if (d->store.deleteProfile (idToDelete, replacementId).wasOk())
                                                            {
                                                                d->loadFromStore (replacementId);
                                                                if (d->callbacks.onSaved) d->callbacks.onSaved();
                                                            }
                                                        }
                                                }));
            return;
        }

        doDelete();
    }

    void AiConnectionsDialog::setCurrentAsDefault()
    {
        if (isNewUnsavedProfile)
        {
            if (! saveProfile (false))
                return;
        }
        const auto res = store.setDefaultProfile (draft.id);
        if (res.failed())
        {
            lastStatusSummary = res.getErrorMessage();
            updateStatusAndReadouts();
            return;
        }
        loadFromStore (draft.id);
        lastStatusSummary = "\"" + draft.name + "\" is now the default profile.";
        updateStatusAndReadouts();
    }

    void AiConnectionsDialog::removeCurrentCredential()
    {
        apiKeyEditor.clear();
        replacingCredential = false;
        removingCredential = true;
        if (! isNewUnsavedProfile)
        {
            const auto res = store.removeStoredCredential (draft.id);
            if (res.failed())
            {
                lastDisplayedStatus = as::VerificationStatus::failed;
                lastStatusSummary = res.getErrorMessage();
                updateStatusAndReadouts();
                return;
            }
            removingCredential = false;
        }
        const auto resolved = store.resolveCredential (currentDraft());
        lastStatusSummary = resolved.hasEnvironmentSecret
            ? "Stored key removed. Environment key (" + as::envVarNameFor (draft.provider) + ") is now active."
            : "Stored credential removed for this profile.";
        lastRecoveryHint = resolved.hasEnvironmentSecret
            ? "Unset the environment variable if you want this profile completely disconnected."
            : "Enter a new key when ready to connect.";
        updateCredentialUi();
        updateStatusAndReadouts();
    }

    // ------------------------------------------------------------------------- ListBoxModel
    int AiConnectionsDialog::getNumRows()
    {
        return static_cast<int> (filteredModelIndices.size());
    }

    void AiConnectionsDialog::paintListBoxItem (int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
    {
        if (rowNumber < 0 || static_cast<size_t> (rowNumber) >= filteredModelIndices.size())
            return;

        const auto& m = activeCatalog.models[static_cast<size_t> (filteredModelIndices[static_cast<size_t> (rowNumber)])];
        const bool isCurrent = as::ConnectionService::normalizedModelId (draft.provider, m.id)
                            == as::ConnectionService::normalizedModelId (draft.provider, manualModelEditor.getText().trim());

        g.fillAll (rowIsSelected ? colour::accentSoft : (rowNumber % 2 == 0 ? colour::raised : colour::panel));
        if (isCurrent)
        {
            g.setColour (colour::accent);
            g.fillRect (0, 2, 3, height - 4);
        }

        auto area = juce::Rectangle<int> (8, 0, width - 16, height);

        // Right-side compatibility tag
        juce::String tag;
        juce::Colour tagCol = colour::textFaint;
        if (m.compatibility == as::ModelCompatibility::incompatible)
        {
            tag = m.compatibilityNote.isNotEmpty() ? m.compatibilityNote : "Incompatible";
            tagCol = colour::warning;
        }
        else if (m.supportsTools.has_value() && *m.supportsTools)
        {
            tag = "Tools";
            tagCol = colour::success;
        }
        else if (m.contextLength > 0)
        {
            tag = juce::String (m.contextLength / 1000) + "k ctx";
            tagCol = colour::textDim;
        }

        if (tag.isNotEmpty())
        {
            const auto tagArea = area.removeFromRight (juce::jmin (110, width / 4));
            g.setColour (tagCol);
            g.setFont (font (type::caption));
            g.drawFittedText (tag, tagArea, juce::Justification::centredRight, 1);
            area.removeFromRight (6);
        }

        const juce::String primary = m.id;
        const bool showSub = m.displayName.isNotEmpty() && m.displayName != m.id;
        g.setColour (rowIsSelected || isCurrent ? colour::text : colour::textDim);
        g.setFont (font (type::label, isCurrent ? Weight::semibold : Weight::regular));
        if (showSub)
        {
            const auto left = area.removeFromLeft (juce::jmin (area.getWidth() * 3 / 5, area.getWidth()));
            g.drawFittedText (primary, left, juce::Justification::centredLeft, 1);
            g.setColour (colour::textFaint);
            g.setFont (font (type::caption));
            g.drawFittedText ("  " + m.displayName, area, juce::Justification::centredLeft, 1);
        }
        else
        {
            g.drawFittedText (primary, area, juce::Justification::centredLeft, 1);
        }
    }

    void AiConnectionsDialog::selectedRowsChanged (int lastRowSelected)
    {
        if (suppressUiEvents || lastRowSelected < 0 || static_cast<size_t> (lastRowSelected) >= filteredModelIndices.size())
            return;
        const auto& m = activeCatalog.models[static_cast<size_t> (filteredModelIndices[static_cast<size_t> (lastRowSelected)])];
        manualModelEditor.setText (m.id, true);
    }

    void AiConnectionsDialog::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
    {
        selectedRowsChanged (row);
    }

    void AiConnectionsDialog::returnKeyPressed (int lastRowSelected)
    {
        selectedRowsChanged (lastRowSelected);
    }

    // ------------------------------------------------------------------------- layout & paint
    void AiConnectionsDialog::paint (juce::Graphics& g)
    {
        g.fillAll (colour::panel);

        // Header divider
        const int headerBottom = 78;
        g.setColour (colour::hairline);
        g.fillRect (0, headerBottom - 1, getWidth(), 1);

        // Footer divider
        const int footerTop = getHeight() - 50;
        g.setColour (colour::raised);
        g.fillRect (0, footerTop, getWidth(), 50);
        g.setColour (colour::hairline);
        g.fillRect (0, footerTop, getWidth(), 1);
    }

    void AiConnectionsDialog::resized()
    {
        auto r = getLocalBounds();

        // Pinned header (78 px)
        auto header = r.removeFromTop (78).reduced (space::md, space::xs);
        auto profileRow = header.removeFromTop (28);
        setDefaultButton.setBounds (profileRow.removeFromRight (84));
        profileRow.removeFromRight (space::xs);
        deleteProfileButton.setBounds (profileRow.removeFromRight (60));
        profileRow.removeFromRight (space::xs);
        renameProfileButton.setBounds (profileRow.removeFromRight (64));
        profileRow.removeFromRight (space::xs);
        duplicateProfileButton.setBounds (profileRow.removeFromRight (74));
        profileRow.removeFromRight (space::xs);
        newProfileButton.setBounds (profileRow.removeFromRight (48));
        profileRow.removeFromRight (space::sm);
        profileSelector.setBounds (profileRow);

        header.removeFromTop (space::xs + 2);
        auto tabRow = header.removeFromTop (26);
        const int tabCount = providerTabs.size();
        const int gap = space::xs;
        const int tabW = tabCount > 0 ? juce::jmax (70, (tabRow.getWidth() - gap * (tabCount - 1)) / tabCount) : 80;
        for (int i = 0; i < tabCount; ++i)
        {
            providerTabs[i]->setBounds (tabRow.removeFromLeft (i == tabCount - 1 ? tabRow.getWidth() : tabW));
            tabRow.removeFromLeft (gap);
        }

        // Pinned footer (50 px)
        auto footer = r.removeFromBottom (50).reduced (space::md, space::sm + 2);
        saveAndUseButton.setBounds (footer.removeFromRight (92));
        footer.removeFromRight (space::xs);
        saveButton.setBounds (footer.removeFromRight (64));
        footer.removeFromRight (space::xs);
        cancelButton.setBounds (footer.removeFromRight (68));

        refreshModelsButton.setBounds (footer.removeFromLeft (108));
        footer.removeFromLeft (space::xs);
        testConnectionButton.setBounds (footer.removeFromLeft (112));
        footer.removeFromLeft (space::xs);
        testModelToolsButton.setBounds (footer.removeFromLeft (132));
        footer.removeFromLeft (space::xs);
        stopOpButton.setBounds (footer.removeFromLeft (56));

        // Scrollable body
        viewport.setBounds (r);
        layoutForm();
    }

    void AiConnectionsDialog::layoutForm()
    {
        const int w = juce::jmax (520, viewport.getMaximumVisibleWidth());
        constexpr int labelW = 126;
        constexpr int pad = space::md;
        const int fieldX = pad + labelW + space::sm;
        const int fieldW = juce::jmax (240, w - fieldX - pad);

        form->sections.clear();
        form->fieldLabels.clear();

        int y = space::sm;
        const auto addSection = [&] (const juce::String& title)
        {
            form->sections.push_back ({ title, y });
            y += 24;
        };
        const auto addLabel = [&] (const juce::String& text, int rowY, int rowH = 26)
        {
            form->fieldLabels.push_back ({ text, juce::Rectangle<int> (pad, rowY, labelW, rowH) });
        };

        // Profile name
        addLabel ("Profile name", y);
        profileNameEditor.setBounds (fieldX, y, fieldW, 26);
        y += 34;

        // 1. Server
        addSection ("Server");
        const bool nativeCloud = as::isNativeCloudProvider (draft.provider);
        baseUrlEditor.setVisible (! nativeCloud || allowLoopbackCloud);
        allowRemoteToggle.setVisible (! nativeCloud);

        if (! nativeCloud || allowLoopbackCloud)
        {
            addLabel ("Base URL", y);
            baseUrlEditor.setBounds (fieldX, y, fieldW, 26);
            y += 30;
        }
        if (! nativeCloud)
        {
            allowRemoteToggle.setBounds (fieldX, y, fieldW, 24);
            y += 26;
        }

        destinationReadout.setBounds (fieldX, y, fieldW, 20);
        y += 22;

        if (providerKeyLink.isVisible())
        {
            providerKeyLink.setBounds (fieldX, y, juce::jmin (260, fieldW), 20);
            y += 22;
        }
        if (pastedEndpointBanner.isVisible())
        {
            pastedEndpointBanner.setBounds (fieldX, y, fieldW - 166, 24);
            useSuggestedUrlButton.setBounds (fieldX + fieldW - 160, y, 160, 24);
            y += 28;
        }
        y += 4;

        // 2. Credential
        addSection ("Credential");
        addLabel ("API key", y);
        const int badgeW = 92;
        const int btnW = 72;
        const int keyFieldW = juce::jmax (120, fieldW - badgeW - btnW * 2 - space::xs * 3);
        apiKeyEditor.setBounds (fieldX, y, keyFieldW, 26);
        credentialBadge.setBounds (fieldX + keyFieldW + space::xs, y + 2, badgeW, 22);
        replaceKeyButton.setBounds (credentialBadge.getRight() + space::xs, y, btnW, 26);
        removeKeyButton.setBounds (replaceKeyButton.getRight() + space::xs, y, btnW, 26);
        y += 30;

        sessionOnlyToggle.setBounds (fieldX, y, fieldW, 24);
        y += 26;

        if (originWarningLabel.isVisible())
        {
            originWarningLabel.setBounds (fieldX, y, fieldW, 22);
            y += 24;
        }
        y += 4;

        // 3. Model (Manual ID + Searchable Browse List — ALWAYS shown for EVERY provider)
        addSection ("Model");
        addLabel ("Model ID (manual)", y);
        const int mBadgeW = 152;
        manualModelEditor.setBounds (fieldX, y, juce::jmax (140, fieldW - mBadgeW - space::xs), 26);
        manualModelBadge.setBounds (manualModelEditor.getRight() + space::xs, y + 2, mBadgeW, 22);
        y += 30;

        addLabel ("Browse models", y);
        modelSearchEditor.setBounds (fieldX, y, fieldW, 26);
        y += 30;

        const int listH = 128;
        modelList.setBounds (fieldX, y, fieldW, listH);
        y += listH + 4;

        modelSuggestionLabel.setBounds (fieldX, y, fieldW, 20);
        y += 24;

        // 4. Advanced & Safety
        addSection ("Advanced & safety");
        const bool isClaude = draft.provider == as::ProviderKind::anthropic;
        const bool isGemini = draft.provider == as::ProviderKind::gemini;
        effortBox.setVisible (isClaude);
        thinkingBox.setVisible (isGemini);

        if (isClaude)
        {
            addLabel ("Effort", y);
            effortBox.setBounds (fieldX, y, juce::jmin (220, fieldW), 26);
            y += 30;
        }
        else if (isGemini)
        {
            addLabel ("Thinking level", y);
            thinkingBox.setBounds (fieldX, y, juce::jmin (220, fieldW), 26);
            y += 30;
        }

        addLabel ("Tokens / Timeout", y);
        const int halfW = juce::jmax (90, (fieldW - space::sm) / 2);
        maxTokensEditor.setBounds (fieldX, y, halfW, 26);
        timeoutEditor.setBounds (fieldX + halfW + space::sm, y, fieldW - halfW - space::sm, 26);
        y += 30;

        contextNoteLabel.setBounds (fieldX, y, fieldW, 20);
        y += 22;

        confirmRemovalsToggle.setBounds (fieldX, y, fieldW, 24);
        y += 30;

        // 5. Status & Diagnostics
        addSection ("Status & diagnostics");
        statusPillLabel.setBounds (pad, y, labelW, 24);
        statusSummaryLabel.setBounds (fieldX, y, fieldW, 24);
        y += 26;

        recoveryHintLabel.setBounds (fieldX, y, fieldW, 22);
        y += 24;

        testDisclosureLabel.setBounds (fieldX, y, fieldW, 20);
        y += 24;

        toggleDetailsButton.setBounds (fieldX, y, 108, 24);
        copyDiagnosticsButton.setBounds (toggleDetailsButton.getRight() + space::xs, y, 128, 24);
        y += 30;

        errorDetailsEditor.setVisible (detailsExpanded);
        if (detailsExpanded)
        {
            errorDetailsEditor.setBounds (fieldX, y, fieldW, 88);
            y += 96;
        }

        form->setSize (w, juce::jmax (y + space::md, viewport.getHeight()));
        form->repaint();
    }

    // ------------------------------------------------------------------------- programmatic / test API
    void AiConnectionsDialog::selectProfileById (const juce::String& profileId)
    {
        for (size_t i = 0; i < state.profiles.size(); ++i)
            if (state.profiles[i].id == profileId)
            {
                profileSelector.setSelectedItemIndex (static_cast<int> (i), juce::dontSendNotification);
                isNewUnsavedProfile = false;
                loadProfileIntoEditor (state.profiles[i]);
                return;
            }
    }

    void AiConnectionsDialog::selectProvider (as::ProviderKind p) { switchProviderTab (p); }
    void AiConnectionsDialog::setProfileNameText (const juce::String& name)
    {
        profileNameEditor.setText (name, false);
        markDraftEdited();
    }
    void AiConnectionsDialog::setBaseUrlText (const juce::String& url)
    {
        baseUrlEditor.setText (url, false);
        markDraftEdited();
        updateStatusAndReadouts();
        layoutForm();
    }
    void AiConnectionsDialog::setAllowRemote (bool allow) { allowRemoteToggle.setToggleState (allow, juce::sendNotificationSync); }
    void AiConnectionsDialog::setManualModelText (const juce::String& modelId)
    {
        manualModelEditor.setText (modelId, false);
        markDraftEdited();
        updateStatusAndReadouts();
    }
    juce::String AiConnectionsDialog::manualModelText() const { return manualModelEditor.getText().trim(); }
    void AiConnectionsDialog::setModelSearchText (const juce::String& query)
    {
        modelSearchEditor.setText (query, false);
        updateFilteredModels();
    }
    int AiConnectionsDialog::filteredModelRowCount() const { return static_cast<int> (filteredModelIndices.size()); }

    void AiConnectionsDialog::selectModelRow (int row)
    {
        if (row >= 0 && row < getNumRows())
        {
            modelList.selectRow (row);
            selectedRowsChanged (row);
        }
    }

    void AiConnectionsDialog::populateCatalogForTest (const as::ModelCatalogResult& result)
    {
        activeCatalog = result;
        updateFilteredModels();
        updateStatusAndReadouts();
    }

    void AiConnectionsDialog::setDiagnosticsVisible (bool show)
    {
        detailsExpanded = show;
        toggleDetailsButton.setButtonText (detailsExpanded ? "Hide details" : "Show details");
        layoutForm();
    }

    juce::String AiConnectionsDialog::safeDiagnosticsText() const
    {
        auto info = lastDiagnostics;
        info.appVersion = appVersionString();
        info.provider = draft.provider;
        return as::formatSafeDiagnostics (info);
    }

    void AiConnectionsDialog::previewForScreenshot (bool localPreset)
    {
        cancelInFlightOperations();
        suppressUiEvents = true;
        apiKeyEditor.clear();   // NEVER show any real key in a screenshot

        as::ModelCatalogResult demoCat;
        demoCat.ok = true;
        if (localPreset)
        {
            draft = as::ConnectionProfile::makeDefault (as::ProviderKind::ollama, "preview_local", "Studio Ollama (Local)");
            draft.baseUrl = "http://127.0.0.1:11434/v1";
            draft.modelId = "studio/voice:v2";
            demoCat.models = {
                { "qwen3.5:9b", "qwen3.5:9b", "Qwen 3.5 9B", 32768, as::ModelCompatibility::compatible, {}, true },
                { "llama3.2:latest", "llama3.2:latest", "Llama 3.2", 16384, as::ModelCompatibility::compatible, {}, true },
                { "mistral-small:24b", "mistral-small:24b", "Mistral Small 24B", 32768, as::ModelCompatibility::compatible, {}, true }
            };
            lastDisplayedStatus = as::VerificationStatus::toolsVerified;
            lastStatusSummary = "Tools verified: model \"studio/voice:v2\" completed synthetic generation and mock ping_tool round trip.";
            lastRecoveryHint = "Manual model ID preserved even when not in server listing.";
        }
        else
        {
            draft = as::ConnectionProfile::makeDefault (as::ProviderKind::anthropic, "preview_claude", "Anthropic Claude");
            draft.modelId = "claude-sonnet-5-5";
            demoCat.models = {
                { "claude-opus-5-5", "claude-opus-5-5", "Claude Opus 5.5", 200000, as::ModelCompatibility::compatible, {}, true },
                { "claude-sonnet-5-5", "claude-sonnet-5-5", "Claude Sonnet 5.5", 200000, as::ModelCompatibility::compatible, {}, true },
                { "claude-haiku-5-5", "claude-haiku-5-5", "Claude Haiku 5.5", 200000, as::ModelCompatibility::compatible, {}, true }
            };
            lastDisplayedStatus = as::VerificationStatus::toolsVerified;
            lastStatusSummary = "Tools verified: claude-sonnet-5-5 passed synthetic generation + mock tool round trip.";
            lastRecoveryHint = "Choose any discovered model or type a new model ID manually.";
        }

        profileSelector.clear (juce::dontSendNotification);
        profileSelector.addItem ("Anthropic Claude  (Active)", 1);
        profileSelector.addItem ("Google Gemini", 2);
        profileSelector.addItem ("Studio Ollama (Local)", 3);
        profileSelector.setSelectedItemIndex (localPreset ? 2 : 0, juce::dontSendNotification);

        profileNameEditor.setText (draft.name, false);
        baseUrlEditor.setText (draft.baseUrl, false);
        allowRemoteToggle.setToggleState (false, juce::dontSendNotification);
        manualModelEditor.setText (draft.modelId, false);
        effortBox.setSelectedItemIndex (0, juce::dontSendNotification);
        thinkingBox.setSelectedItemIndex (0, juce::dontSendNotification);
        activeCatalog = demoCat;
        suppressUiEvents = false;

        styleAllControls();
        credentialBadge.setText (localPreset ? "Not required" : "Environment", juce::dontSendNotification);
        stylePillLabel (credentialBadge, localPreset ? colour::textDim : colour::success);
        apiKeyEditor.setTextToShowWhenEmpty (localPreset ? "Optional bearer token" : "Using ANTHROPIC_API_KEY from environment", colour::textFaint);
        updateFilteredModels();
        updateStatusAndReadouts();
        updateFooterButtons();
        setSize (760, 620);
        resized();
    }
}
