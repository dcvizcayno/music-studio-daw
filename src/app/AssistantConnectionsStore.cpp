#include "AssistantConnectionsStore.h"
#include "Secrets.h"

#include <algorithm>
#include <mutex>
#include <set>

namespace ms::app
{
    namespace as = ms::assistant;

    namespace
    {
        constexpr int currentSchemaVersion = 2;

        // Runtime verification and session keys shared across SetupWindow & AssistantPanel in one process.
        std::mutex& sharedRuntimeMutex()
        {
            static std::mutex m;
            return m;
        }

        std::map<juce::String, as::VerificationState>& sharedVerifications()
        {
            static std::map<juce::String, as::VerificationState> v;
            return v;
        }

        std::map<juce::String, juce::String>& sharedSessionKeys()
        {
            static std::map<juce::String, juce::String> k;
            return k;
        }

        std::vector<AssistantConnectionsStore::Listener*>& globalListeners()
        {
            static std::vector<AssistantConnectionsStore::Listener*> l;
            return l;
        }

        as::ProviderKind inferLocalProviderKind (const juce::String& baseUrl)
        {
            const auto u = baseUrl.trim().toLowerCase();
            if (u.contains (":11434")) return as::ProviderKind::ollama;
            if (u.contains (":1234"))  return as::ProviderKind::lmStudio;
            if (u.contains (":8080"))  return as::ProviderKind::llamaCpp;
            return as::ProviderKind::openAiCompatible;
        }

        juce::PropertiesFile::Options defaultOptions()
        {
            juce::PropertiesFile::Options o;
            o.applicationName = "assistant";
            o.folderName = "Music Studio";
            o.filenameSuffix = ".settings";
            o.osxLibrarySubFolder = "Application Support";
            o.storageFormat = juce::PropertiesFile::storeAsXML;
            return o;
        }
    }

    // ========================================================================= ConnectionsState
    const as::ConnectionProfile* ConnectionsState::findProfile (const juce::String& id) const &
    {
        for (const auto& p : profiles)
            if (p.id == id)
                return &p;
        return nullptr;
    }

    as::ConnectionProfile* ConnectionsState::findProfile (const juce::String& id) &
    {
        for (auto& p : profiles)
            if (p.id == id)
                return &p;
        return nullptr;
    }

    const as::ConnectionProfile* ConnectionsState::activeProfile() const &
    {
        if (activeProfileId.isEmpty())
            return nullptr;
        return findProfile (activeProfileId);
    }

    // ========================================================================= AssistantConnectionsStore
    AssistantConnectionsStore::AssistantConnectionsStore()
        : props (std::make_unique<juce::PropertiesFile> (defaultOptions()))
    {
        migratePlaintextSecrets();
    }

    AssistantConnectionsStore::AssistantConnectionsStore (const juce::File& customFile,
                                                          EnvLookup env,
                                                          SaveHook hook)
        : envLookup (std::move (env)), saveHook (std::move (hook))
    {
        juce::PropertiesFile::Options o;
        o.storageFormat = juce::PropertiesFile::storeAsXML;
        props = std::make_unique<juce::PropertiesFile> (customFile, o);
        migratePlaintextSecrets();
    }

    void AssistantConnectionsStore::migratePlaintextSecrets()
    {
        bool moved = false;
        for (const auto* key : { "apiKey", "geminiApiKey", "localApiKey" })
            if (secrets::needsMigration (*props, key))
            {
                secrets::write (*props, key, props->getValue (key));
                moved = true;
            }
        if (moved)
            (void) commitToDisk();
    }

    juce::File AssistantConnectionsStore::file() const
    {
        return props->getFile();
    }

    juce::String AssistantConnectionsStore::readEnv (const juce::String& varName) const
    {
        if (varName.isEmpty())
            return {};
        if (envLookup)
            return envLookup (varName);
        return juce::SystemStats::getEnvironmentVariable (varName, {});
    }

    bool AssistantConnectionsStore::commitToDisk()
    {
        if (saveHook)
            return saveHook (*props);
        return secrets::save (*props);
    }

    ConnectionsState AssistantConnectionsStore::migrateLegacyV1()
    {
        ConnectionsState state;
        state.schemaVersion = currentSchemaVersion;
        state.confirmRemovals = props->getBoolValue ("confirmRemovals", true);
        state.showToolDetails = props->getBoolValue ("showToolDetails", false);

        // 1. Legacy Claude profile (references existing encrypted "apiKey" without copying).
        {
            auto p = as::ConnectionProfile::makeDefault (as::ProviderKind::anthropic, "legacy_claude", "Anthropic Claude");
            p.secretKeyRef = "apiKey";
            const auto m = props->getValue ("model", p.modelId).trim();
            if (m.isNotEmpty())
                p.modelId = m;
            p.effort = props->getValue ("effort", "medium").trim().toLowerCase();
            state.profiles.push_back (std::move (p));
        }

        // 2. Legacy Gemini profile (references existing encrypted "geminiApiKey" without copying).
        {
            auto p = as::ConnectionProfile::makeDefault (as::ProviderKind::gemini, "legacy_gemini", "Google Gemini");
            p.secretKeyRef = "geminiApiKey";
            const auto m = props->getValue ("geminiModel", p.modelId).trim();
            if (m.isNotEmpty())
                p.modelId = m;
            p.thinkingLevel = props->getValue ("geminiThinking", "medium").trim().toLowerCase();
            state.profiles.push_back (std::move (p));
        }

        // 3. Legacy Local profile (references existing encrypted "localApiKey" without copying).
        {
            const auto url = props->getValue ("localBaseUrl", "http://localhost:11434/v1").trim();
            const auto kind = inferLocalProviderKind (url);
            auto p = as::ConnectionProfile::makeDefault (kind, "legacy_local", as::providerDisplayName (kind));
            p.baseUrl = url.isNotEmpty() ? url : as::defaultBaseUrlFor (kind);
            const auto m = props->getValue ("localModel", p.modelId).trim();
            if (m.isNotEmpty())
                p.modelId = m;
            p.allowRemote = props->getBoolValue ("localAllowRemote", false);
            p.secretKeyRef = "localApiKey";
            if (secrets::read (*props, "localApiKey").isNotEmpty())
                p.credentialOrigin = as::ConnectionService::originOf (p.baseUrl);
            state.profiles.push_back (std::move (p));
        }

        const auto legacyProv = props->getValue ("provider", "claude").trim().toLowerCase();
        if (legacyProv == "gemini")
            state.activeProfileId = "legacy_gemini";
        else if (legacyProv == "local")
            state.activeProfileId = "legacy_local";
        else
            state.activeProfileId = "legacy_claude";
        state.defaultProfileId = state.activeProfileId;

        // Persist v2 cleanly; legacy v1 keys remain intact if disk write fails so nothing is lost.
        (void) writeState (state);
        return state;
    }

    ConnectionsState AssistantConnectionsStore::load()
    {
        props->reload();
        ConnectionsState state;
        state.confirmRemovals = props->getBoolValue ("confirmRemovals", true);
        state.showToolDetails = props->getBoolValue ("showToolDetails", false);

        const int ver = props->getIntValue ("connectionsSchemaVersion", 0);
        const auto rawJson = props->getValue ("profilesJson");
        if (ver < currentSchemaVersion || rawJson.trim().isEmpty())
        {
            state = migrateLegacyV1();
        }
        else
        {
            state.schemaVersion = ver;
            state.activeProfileId = props->getValue ("activeProfileId").trim();
            state.defaultProfileId = props->getValue ("defaultProfileId").trim();

            juce::var parsed;
            if (juce::JSON::parse (rawJson, parsed).wasOk() && parsed.isArray())
            {
                std::set<juce::String> seenIds;
                for (const auto& item : *parsed.getArray())
                    if (auto p = as::ConnectionProfile::fromVar (item); p && seenIds.insert (p->id).second)
                        state.profiles.push_back (std::move (*p));
            }
            if (state.profiles.empty())
                state = migrateLegacyV1();
        }

        // Attach runtime credential source, session key, and verification state.
        for (auto& p : state.profiles)
        {
            p.sessionApiKey = sessionKey (p.id);
            const auto resolved = resolveCredential (p);
            p.credentialSource = resolved.source;
            if (const auto v = verification (p.id); v.has_value()
                && v->verifiedModelId == p.modelId
                && v->verifiedEndpoint == as::ConnectionService::sanitizedDestination (p))
            {
                p.verification = *v;
            }
            else
            {
                const auto val = as::ConnectionService::validateDraft (p, resolved.secret);
                p.verification.invalidate (val.valid);
            }
        }
        return state;
    }

    ResolvedCredential AssistantConnectionsStore::resolveCredential (const as::ConnectionProfile& p) const
    {
        ResolvedCredential out;
        const auto stored = p.secretKeyRef.isNotEmpty() ? secrets::read (*props, p.secretKeyRef) : juce::String();
        const auto envName = as::envVarNameFor (p.provider);
        const auto envVal = envName.isNotEmpty() ? readEnv (envName) : juce::String();

        out.hasStoredSecret = stored.isNotEmpty();
        out.hasEnvironmentSecret = envVal.isNotEmpty();

        const auto sess = p.sessionApiKey.isNotEmpty() ? p.sessionApiKey : sessionKey (p.id);
        if (p.sessionOnlyCredential && sess.isNotEmpty())
        {
            out.secret = sess;
            out.source = as::CredentialSource::sessionOnly;
            return out;
        }
        if (stored.isNotEmpty())
        {
            out.secret = stored;
            out.source = as::CredentialSource::stored;
            return out;
        }
        if (envVal.isNotEmpty())
        {
            out.secret = envVal;
            out.source = as::CredentialSource::environment;
            return out;
        }
        out.source = as::isNativeCloudProvider (p.provider)
                         ? as::CredentialSource::missing
                         : as::CredentialSource::notRequired;
        return out;
    }

    juce::Result AssistantConnectionsStore::writeState (const ConnectionsState& state)
    {
        juce::Array<juce::var> arr;
        for (const auto& p : state.profiles)
            arr.add (p.toVar());

        props->setValue ("connectionsSchemaVersion", currentSchemaVersion);
        props->setValue ("profilesJson", juce::JSON::toString (juce::var (arr), true));
        props->setValue ("activeProfileId", state.activeProfileId);
        props->setValue ("defaultProfileId", state.defaultProfileId);
        props->setValue ("confirmRemovals", state.confirmRemovals);
        props->setValue ("showToolDetails", state.showToolDetails);

        if (! commitToDisk())
            return juce::Result::fail ("Could not save AI connection settings to " + file().getFullPathName()
                                       + ". Check folder permissions and disk space; your unsaved draft has been kept.");
        return juce::Result::ok();
    }

    juce::Result AssistantConnectionsStore::upsertProfile (const as::ConnectionProfile& draftIn,
                                                           SecretUpdateMode secretMode,
                                                           const juce::String& newSecret,
                                                           bool activate,
                                                           bool setAsDefault)
    {
        auto state = load();
        auto draft = draftIn;
        draft.name = draft.name.trim();
        if (draft.name.isEmpty())
            draft.name = as::providerDisplayName (draft.provider);
        draft.modelId = draft.modelId.trim();
        draft.baseUrl = as::isNativeCloudProvider (draft.provider)
                            ? as::defaultBaseUrlFor (draft.provider)
                            : draft.baseUrl.trim();
        if (draft.id.isEmpty())
            draft.id = "profile_" + juce::Uuid().toString();
        if (draft.secretKeyRef.isEmpty())
            draft.secretKeyRef = "profileSecret_" + draft.id;

        // Snapshot prior secret value so we can roll back cleanly if disk write fails.
        const auto priorStoredSecret = secrets::read (*props, draft.secretKeyRef);
        bool secretMutated = false;

        if (secretMode == SecretUpdateMode::storeNew)
        {
            const auto clean = newSecret.trim();
            draft.sessionOnlyCredential = false;
            clearSessionKey (draft.id);
            secrets::write (*props, draft.secretKeyRef, clean);
            secretMutated = true;
            if (! as::isNativeCloudProvider (draft.provider))
                draft.credentialOrigin = clean.isNotEmpty() ? as::ConnectionService::originOf (draft.baseUrl) : juce::String();
            ++credRevision;
        }
        else if (secretMode == SecretUpdateMode::removeStored)
        {
            draft.sessionOnlyCredential = false;
            clearSessionKey (draft.id);
            secrets::write (*props, draft.secretKeyRef, {});
            secretMutated = true;
            draft.credentialOrigin.clear();
            ++credRevision;
        }
        else if (secretMode == SecretUpdateMode::sessionOnly)
        {
            draft.sessionOnlyCredential = true;
            setSessionKey (draft.id, newSecret.trim());
            if (! as::isNativeCloudProvider (draft.provider))
                draft.credentialOrigin = newSecret.trim().isNotEmpty() ? as::ConnectionService::originOf (draft.baseUrl) : juce::String();
            ++credRevision;
        }

        if (auto* existing = state.findProfile (draft.id))
            *existing = draft;
        else
            state.profiles.push_back (draft);

        if (activate)
            state.activeProfileId = draft.id;
        if (setAsDefault || state.defaultProfileId.isEmpty())
            state.defaultProfileId = draft.id;

        const auto res = writeState (state);
        if (res.failed())
        {
            if (secretMutated)
                secrets::write (*props, draft.secretKeyRef, priorStoredSecret);
            return res;
        }

        // Preserve verification if the saved draft carries a matching verification for this model/endpoint.
        if (draft.verification.verifiedModelId == draft.modelId
            && draft.verification.verifiedEndpoint == as::ConnectionService::sanitizedDestination (draft))
            setVerification (draft.id, draft.verification);

        broadcastChanged();
        return juce::Result::ok();
    }

    juce::Result AssistantConnectionsStore::duplicateProfile (const juce::String& sourceId,
                                                              const juce::String& newName,
                                                              juce::String* createdIdOut)
    {
        auto state = load();
        const auto* src = state.findProfile (sourceId);
        if (src == nullptr)
            return juce::Result::fail ("Profile not found.");

        as::ConnectionProfile copy = *src;
        copy.id = "profile_" + juce::Uuid().toString();
        copy.name = newName.trim().isNotEmpty() ? newName.trim() : (src->name + " (Copy)");
        // NEVER copy secrets on duplicate: fresh unpopulated secretKeyRef & empty session key!
        copy.secretKeyRef = "profileSecret_" + copy.id;
        copy.credentialOrigin.clear();
        copy.sessionOnlyCredential = false;
        copy.sessionApiKey.clear();
        copy.verification.invalidate (false);

        state.profiles.push_back (copy);
        const auto res = writeState (state);
        if (res.wasOk())
        {
            if (createdIdOut != nullptr)
                *createdIdOut = copy.id;
            broadcastChanged();
        }
        return res;
    }

    juce::Result AssistantConnectionsStore::renameProfile (const juce::String& profileId, const juce::String& newName)
    {
        const auto clean = newName.trim();
        if (clean.isEmpty())
            return juce::Result::fail ("Enter a profile name.");
        auto state = load();
        auto* p = state.findProfile (profileId);
        if (p == nullptr)
            return juce::Result::fail ("Profile not found.");
        p->name = clean;
        const auto res = writeState (state);
        if (res.wasOk())
            broadcastChanged();
        return res;
    }

    juce::Result AssistantConnectionsStore::deleteProfile (const juce::String& profileId,
                                                           const juce::String& replacementActiveId)
    {
        auto state = load();
        const auto it = std::find_if (state.profiles.begin(), state.profiles.end(),
                                      [&] (const auto& p) { return p.id == profileId; });
        if (it == state.profiles.end())
            return juce::Result::fail ("Profile not found.");

        const auto keyRef = it->secretKeyRef;
        state.profiles.erase (it);

        if (state.activeProfileId == profileId)
            state.activeProfileId = state.findProfile (replacementActiveId) != nullptr ? replacementActiveId : juce::String();
        if (state.defaultProfileId == profileId)
            state.defaultProfileId = state.activeProfileId.isNotEmpty()
                                         ? state.activeProfileId
                                         : (state.profiles.empty() ? juce::String() : state.profiles.front().id);

        // Remove dedicated secret only if no remaining profile references the same secretKeyRef.
        bool stillReferenced = false;
        for (const auto& p : state.profiles)
            if (p.secretKeyRef == keyRef)
                stillReferenced = true;

        const auto priorSecret = keyRef.isNotEmpty() ? secrets::read (*props, keyRef) : juce::String();
        if (! stillReferenced && keyRef.isNotEmpty())
            secrets::write (*props, keyRef, {});

        const auto res = writeState (state);
        if (res.failed())
        {
            if (! stillReferenced && keyRef.isNotEmpty())
                secrets::write (*props, keyRef, priorSecret);
            return res;
        }
        clearSessionKey (profileId);
        {
            const std::lock_guard<std::mutex> lock (sharedRuntimeMutex());
            sharedVerifications().erase (profileId);
        }
        ++credRevision;
        broadcastChanged();
        return juce::Result::ok();
    }

    juce::Result AssistantConnectionsStore::setActiveProfile (const juce::String& profileId)
    {
        auto state = load();
        if (profileId.isNotEmpty() && state.findProfile (profileId) == nullptr)
            return juce::Result::fail ("Selected profile does not exist.");
        state.activeProfileId = profileId;
        const auto res = writeState (state);
        if (res.wasOk())
            broadcastChanged();
        return res;
    }

    juce::Result AssistantConnectionsStore::setDefaultProfile (const juce::String& profileId)
    {
        auto state = load();
        if (state.findProfile (profileId) == nullptr)
            return juce::Result::fail ("Selected profile does not exist.");
        state.defaultProfileId = profileId;
        const auto res = writeState (state);
        if (res.wasOk())
            broadcastChanged();
        return res;
    }

    juce::Result AssistantConnectionsStore::removeStoredCredential (const juce::String& profileId)
    {
        auto state = load();
        auto* p = state.findProfile (profileId);
        if (p == nullptr)
            return juce::Result::fail ("Profile not found.");
        return upsertProfile (*p, SecretUpdateMode::removeStored, {}, false);
    }

    bool AssistantConnectionsStore::option (const juce::String& key, bool fallback) const
    {
        return props->getBoolValue (key, fallback);
    }

    juce::Result AssistantConnectionsStore::setOption (const juce::String& key, bool value)
    {
        props->setValue (key, value);
        if (! commitToDisk())
            return juce::Result::fail ("Could not save preference to " + file().getFullPathName());
        return juce::Result::ok();
    }

    void AssistantConnectionsStore::setSessionKey (const juce::String& profileId, const juce::String& secret)
    {
        sessionKeys[profileId] = secret;
        const std::lock_guard<std::mutex> lock (sharedRuntimeMutex());
        if (secret.isNotEmpty())
            sharedSessionKeys()[profileId] = secret;
        else
            sharedSessionKeys().erase (profileId);
    }

    juce::String AssistantConnectionsStore::sessionKey (const juce::String& profileId) const
    {
        if (const auto it = sessionKeys.find (profileId); it != sessionKeys.end())
            return it->second;
        const std::lock_guard<std::mutex> lock (sharedRuntimeMutex());
        if (const auto it = sharedSessionKeys().find (profileId); it != sharedSessionKeys().end())
            return it->second;
        return {};
    }

    void AssistantConnectionsStore::clearSessionKey (const juce::String& profileId)
    {
        sessionKeys.erase (profileId);
        const std::lock_guard<std::mutex> lock (sharedRuntimeMutex());
        sharedSessionKeys().erase (profileId);
    }

    void AssistantConnectionsStore::setVerification (const juce::String& profileId, const as::VerificationState& v)
    {
        const std::lock_guard<std::mutex> lock (sharedRuntimeMutex());
        sharedVerifications()[profileId] = v;
    }

    std::optional<as::VerificationState> AssistantConnectionsStore::verification (const juce::String& profileId) const
    {
        const std::lock_guard<std::mutex> lock (sharedRuntimeMutex());
        if (const auto it = sharedVerifications().find (profileId); it != sharedVerifications().end())
            return it->second;
        return std::nullopt;
    }

    void AssistantConnectionsStore::broadcastChanged()
    {
        std::vector<Listener*> copy;
        {
            const std::lock_guard<std::mutex> lock (sharedRuntimeMutex());
            copy = globalListeners();
        }
        for (auto* l : copy)
            if (l != nullptr)
                l->aiConnectionsChanged();
    }

    void AssistantConnectionsStore::addGlobalListener (Listener* l)
    {
        if (l == nullptr) return;
        const std::lock_guard<std::mutex> lock (sharedRuntimeMutex());
        auto& v = globalListeners();
        if (std::find (v.begin(), v.end(), l) == v.end())
            v.push_back (l);
    }

    void AssistantConnectionsStore::removeGlobalListener (Listener* l)
    {
        const std::lock_guard<std::mutex> lock (sharedRuntimeMutex());
        auto& v = globalListeners();
        v.erase (std::remove (v.begin(), v.end(), l), v.end());
    }
}
