#include "Secrets.h"

#include <cstring>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <dpapi.h>
#else
 #include <sys/stat.h>
#endif

namespace ms::app::secrets
{
    namespace
    {
        /** The encrypted copy of `key` is stored under this name. */
        juce::String protectedKey (const juce::String& key) { return key + ".protected"; }

        /** Ties the encrypted data to this app, so another program's DPAPI blob is not accepted. */
        constexpr const char* entropy = "Music Studio settings v1";
    }

    bool encryptsAtRest() noexcept
    {
       #if JUCE_WINDOWS
        return true;
       #else
        return false;
       #endif
    }

    juce::String protect (const juce::String& plain)
    {
       #if JUCE_WINDOWS
        const auto utf8 = plain.toStdString();
        DATA_BLOB in { static_cast<DWORD> (utf8.size()), reinterpret_cast<BYTE*> (const_cast<char*> (utf8.data())) };
        DATA_BLOB salt { static_cast<DWORD> (std::strlen (entropy)), reinterpret_cast<BYTE*> (const_cast<char*> (entropy)) };
        DATA_BLOB out {};
        if (! CryptProtectData (&in, L"Music Studio", &salt, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
            return {};
        const auto text = juce::Base64::toBase64 (out.pbData, out.cbData);
        SecureZeroMemory (out.pbData, out.cbData);
        LocalFree (out.pbData);
        return text;
       #else
        juce::ignoreUnused (plain, entropy);
        return {};
       #endif
    }

    juce::String unprotect (const juce::String& protectedText)
    {
       #if JUCE_WINDOWS
        juce::MemoryOutputStream decoded;
        if (protectedText.isEmpty() || ! juce::Base64::convertFromBase64 (decoded, protectedText))
            return {};
        DATA_BLOB in { static_cast<DWORD> (decoded.getDataSize()), static_cast<BYTE*> (const_cast<void*> (decoded.getData())) };
        DATA_BLOB salt { static_cast<DWORD> (std::strlen (entropy)), reinterpret_cast<BYTE*> (const_cast<char*> (entropy)) };
        DATA_BLOB out {};
        if (! CryptUnprotectData (&in, nullptr, &salt, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
            return {};
        const auto text = juce::String::fromUTF8 (reinterpret_cast<const char*> (out.pbData), static_cast<int> (out.cbData));
        SecureZeroMemory (out.pbData, out.cbData);
        LocalFree (out.pbData);
        return text;
       #else
        juce::ignoreUnused (protectedText);
        return {};
       #endif
    }

    juce::String read (const juce::PropertiesFile& props, const juce::String& key)
    {
        if (encryptsAtRest())
            if (const auto stored = props.getValue (protectedKey (key)); stored.isNotEmpty())
                return unprotect (stored);
        return props.getValue (key);
    }

    void write (juce::PropertiesFile& props, const juce::String& key, const juce::String& value)
    {
        if (value.isEmpty())
        {
            props.removeValue (key);
            props.removeValue (protectedKey (key));
            return;
        }
        if (encryptsAtRest())
            if (const auto sealed = protect (value); sealed.isNotEmpty())
            {
                props.setValue (protectedKey (key), sealed);
                props.removeValue (key);
                return;
            }
        // Not encrypted here (or encryption failed): plain, in a file only the user can read.
        props.setValue (key, value);
        props.removeValue (protectedKey (key));
    }

    bool needsMigration (const juce::PropertiesFile& props, const juce::String& key)
    {
        return encryptsAtRest() && props.getValue (key).isNotEmpty();
    }

    void restrictAccess (const juce::File& file)
    {
       #if JUCE_WINDOWS
        juce::ignoreUnused (file);   // per-user AppData already; the secret itself is encrypted
       #else
        const auto folder = file.getParentDirectory();
        if (folder.createDirectory())
            ::chmod (folder.getFullPathName().toRawUTF8(), S_IRWXU);
        if (file.existsAsFile())
            ::chmod (file.getFullPathName().toRawUTF8(), S_IRUSR | S_IWUSR);
       #endif
    }

    bool save (juce::PropertiesFile& props)
    {
        restrictAccess (props.getFile());
        const auto saved = props.saveIfNeeded();
        restrictAccess (props.getFile());   // the file is new after a save: owner only again
        return saved;
    }
}
