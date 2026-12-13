#pragma once

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

/** Credentials in per-user settings files (audit H8).

    On Windows a secret is encrypted with the user's Windows login (DPAPI) before it is written,
    so the settings file holds no readable key. On macOS and Linux the settings folder is made
    private to the user (0700) and the file owner read/write only (0600) before anything is
    written, so no other account can read the key even while the file is being replaced. */
namespace ms::app::secrets
{
    /** True where secrets are encrypted at rest (Windows). */
    [[nodiscard]] bool encryptsAtRest() noexcept;

    /** Reads `key`: the encrypted copy where there is one, otherwise a plain value written by an
        earlier version. Empty when neither is there or the encrypted copy cannot be read (for
        example a settings file copied from another user). */
    [[nodiscard]] juce::String read (const juce::PropertiesFile&, const juce::String& key);

    /** Stores `value` under `key`, encrypted where the system can, and drops any plain copy.
        An empty value removes the secret. Does not save the file. */
    void write (juce::PropertiesFile&, const juce::String& key, const juce::String& value);

    /** True when `key` is still stored as plain text where it could be encrypted. */
    [[nodiscard]] bool needsMigration (const juce::PropertiesFile&, const juce::String& key);

    /** macOS and Linux: makes the folder holding `file` private to the user and the file itself
        owner read/write only. Call before saving a file that holds secrets. No-op elsewhere. */
    void restrictAccess (const juce::File& file);

    /** Saves `props` with its folder and file restricted first (see restrictAccess). */
    bool save (juce::PropertiesFile& props);

    /** Encrypts for the current user (Windows DPAPI) and base64-encodes. Empty on failure or
        where encryptsAtRest() is false. Exposed for tests. */
    [[nodiscard]] juce::String protect (const juce::String& plain);
    /** The reverse of protect(). Empty on failure. */
    [[nodiscard]] juce::String unprotect (const juce::String& protectedText);
}
