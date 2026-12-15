#pragma once

#include <ms/assistant/AiConnections.h>

#include <juce_data_structures/juce_data_structures.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace ms::app
{
    /** Full persisted state for Co-Producer AI connection profiles (schema v2, ADR-0168). */
    struct ConnectionsState
    {
        int schemaVersion = 2;
        std::vector<assistant::ConnectionProfile> profiles;
        juce::String activeProfileId;
        juce::String defaultProfileId;
        bool confirmRemovals = true;
        bool showToolDetails = false;

        [[nodiscard]] const assistant::ConnectionProfile* findProfile (const juce::String& id) const &;
        [[nodiscard]] const assistant::ConnectionProfile* findProfile (const juce::String& id) const && = delete;
        [[nodiscard]] assistant::ConnectionProfile* findProfile (const juce::String& id) &;
        [[nodiscard]] const assistant::ConnectionProfile* activeProfile() const &;
        [[nodiscard]] const assistant::ConnectionProfile* activeProfile() const && = delete;
    };

    /** How a profile save should treat its stored credential. */
    enum class SecretUpdateMode
    {
        keepExisting,   ///< leave stored secret untouched (never writes env keys to disk)
        storeNew,       ///< encrypt & persist `newSecret` under profile.secretKeyRef
        removeStored,   ///< delete stored secret for profile.secretKeyRef
        sessionOnly     ///< keep `newSecret` in memory only; never persist to disk
    };

    struct ResolvedCredential
    {
        juce::String secret;
        assistant::CredentialSource source = assistant::CredentialSource::missing;
        bool hasStoredSecret = false;
        bool hasEnvironmentSecret = false;
    };

    /** Versioned per-user store for Co-Producer AI connection profiles (ADR-0168).
        Wraps `juce::PropertiesFile` + `ms::app::secrets` (DPAPI on Windows, 0700/0600 on
        macOS/Linux), migrates legacy v1 settings idempotently without plaintext secret copies,
        preserves env-key precedence, and reports persistence failures explicitly. */
    class AssistantConnectionsStore
    {
    public:
        using EnvLookup = std::function<juce::String (const juce::String& varName)>;
        using SaveHook = std::function<bool (juce::PropertiesFile&)>;

        /** Production store in `<app-data>/Music Studio/assistant.settings`. */
        AssistantConnectionsStore();
        /** Isolated store at a custom file path (for deterministic tests). */
        explicit AssistantConnectionsStore (const juce::File& customFile,
                                            EnvLookup envLookup = {},
                                            SaveHook saveHook = {});

        [[nodiscard]] juce::File file() const;
        [[nodiscard]] int credentialRevision() const noexcept { return credRevision; }

        /** Loads schema v2 profiles, migrating legacy v1 settings once if needed. */
        [[nodiscard]] ConnectionsState load();

        /** Resolves effective credential & source (session > stored > environment > missing/notRequired). */
        [[nodiscard]] ResolvedCredential resolveCredential (const assistant::ConnectionProfile&) const;

        /** Persists a new or updated profile cleanly. Checks disk write success; leaves active
            profile unchanged unless `activate` is true. Never persists environment keys. */
        [[nodiscard]] juce::Result upsertProfile (const assistant::ConnectionProfile& draft,
                                                  SecretUpdateMode secretMode,
                                                  const juce::String& newSecret,
                                                  bool activate,
                                                  bool setAsDefault = false);

        /** Duplicates `sourceId` under `newName` WITHOUT copying any stored or session secret. */
        [[nodiscard]] juce::Result duplicateProfile (const juce::String& sourceId,
                                                     const juce::String& newName,
                                                     juce::String* createdIdOut = nullptr);

        /** Renames an existing profile cleanly. */
        [[nodiscard]] juce::Result renameProfile (const juce::String& profileId, const juce::String& newName);

        /** Deletes a profile and removes its dedicated secret if no other profile references it.
            If deleting the active profile, sets active to `replacementActiveId` (or empty = disconnected). */
        [[nodiscard]] juce::Result deleteProfile (const juce::String& profileId,
                                                  const juce::String& replacementActiveId = {});

        /** Switches the active profile (empty string leaves Co-Producer disconnected). */
        [[nodiscard]] juce::Result setActiveProfile (const juce::String& profileId);

        /** Marks a profile as the default profile. */
        [[nodiscard]] juce::Result setDefaultProfile (const juce::String& profileId);

        /** Removes the stored credential for one profile only (never touches other profiles or env vars). */
        [[nodiscard]] juce::Result removeStoredCredential (const juce::String& profileId);

        /** Panel options ("confirmRemovals", "showToolDetails"). */
        [[nodiscard]] bool option (const juce::String& key, bool fallback) const;
        [[nodiscard]] juce::Result setOption (const juce::String& key, bool value);

        /** In-memory session keys (never written to disk). */
        void setSessionKey (const juce::String& profileId, const juce::String& secret);
        [[nodiscard]] juce::String sessionKey (const juce::String& profileId) const;
        void clearSessionKey (const juce::String& profileId);

        /** Session-scoped verification cache (runtime only, keyed by profileId). */
        void setVerification (const juce::String& profileId, const assistant::VerificationState&);
        [[nodiscard]] std::optional<assistant::VerificationState> verification (const juce::String& profileId) const;

        /** Shared singleton runtime cache so SetupWindow and AssistantPanel stay synchronized. */
        static void broadcastChanged();
        struct Listener
        {
            virtual ~Listener() = default;
            virtual void aiConnectionsChanged() = 0;
        };
        static void addGlobalListener (Listener*);
        static void removeGlobalListener (Listener*);

    private:
        void migratePlaintextSecrets();
        ConnectionsState migrateLegacyV1();
        [[nodiscard]] juce::Result writeState (const ConnectionsState&);
        [[nodiscard]] juce::String readEnv (const juce::String& varName) const;
        [[nodiscard]] bool commitToDisk();

        std::unique_ptr<juce::PropertiesFile> props;
        EnvLookup envLookup;
        SaveHook saveHook;
        std::map<juce::String, juce::String> sessionKeys;
        int credRevision = 1;
    };
}
