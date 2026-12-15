#include "ms/engine/PluginRemoval.h"

#include <ms/dsp/Effects.h>

#include <algorithm>
#include <set>

#if JUCE_WINDOWS
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
    #include <shellapi.h>
    #include <shlobj.h>
    #include <shobjidl.h>
    #ifndef FOFX_RECYCLEONDELETE
        #define FOFX_RECYCLEONDELETE 0x00080000
    #endif
    #ifndef FOFX_EARLYFAILURE
        #define FOFX_EARLYFAILURE 0x00100000
    #endif
    #ifndef TSF_DELETE_RECYCLE_IF_POSSIBLE
        #define TSF_DELETE_RECYCLE_IF_POSSIBLE 0x00000080
    #endif
#else
    #include <sys/stat.h>
#endif

namespace ms::engine
{
    namespace
    {
        bool isStrictlyInsideRoot (const juce::String& candidatePath, const juce::File& root)
        {
            const auto rootKey = normalizePluginPathKey (root.getFullPathName());
            const auto candKey = normalizePluginPathKey (candidatePath);
            if (rootKey.isEmpty() || candKey.isEmpty() || candKey == rootKey)
                return false;
            if (! candKey.startsWith (rootKey))
                return false;
            const auto nextChar = candKey[rootKey.length()];
            return nextChar == '/' || nextChar == '\\';
        }

        juce::File findContainingRoot (const juce::String& path, const juce::Array<juce::File>& roots)
        {
            juce::File best;
            int bestLen = -1;
            for (const auto& r : roots)
            {
                if (isStrictlyInsideRoot (path, r))
                {
                    const int len = r.getFullPathName().length();
                    if (len > bestLen)
                    {
                        best = r;
                        bestLen = len;
                    }
                }
            }
            return best;
        }

        bool isRootItselfOrAncestor (const juce::String& path, const juce::Array<juce::File>& roots)
        {
            const auto key = normalizePluginPathKey (path);
            if (key.isEmpty())
                return true;
            for (const auto& r : roots)
            {
                const auto rk = normalizePluginPathKey (r.getFullPathName());
                if (rk.isEmpty())
                    continue;
                if (key == rk)
                    return true;
                if (rk.startsWith (key))
                {
                    const auto next = rk[key.length()];
                    if (next == '/' || next == '\\')
                        return true;
                }
            }
            return false;
        }

        bool isSupportedRemovableFormat (const juce::String& fmt)
        {
            return fmt == "VST3" || fmt == "CLAP" || fmt == "AudioUnit" || fmt == "LV2";
        }

        bool hasRecognizedPluginStructure (const juce::File& file, const juce::String& expectedFormat, juce::String& reasonOut)
        {
            if (! file.exists())
            {
                reasonOut = "Plugin file is not present on disk.";
                return false;
            }
            const auto extFmt = pluginFormatOf (file);
            if (extFmt.isEmpty() || extFmt != expectedFormat || ! isSupportedRemovableFormat (extFmt))
            {
                reasonOut = "File extension and format metadata do not match a removable standalone plugin format.";
                return false;
            }

            if (extFmt == "AudioUnit")
            {
                if (! file.isDirectory())
                {
                    reasonOut = "AudioUnit (.component) must be a complete bundle directory.";
                    return false;
                }
                if (! file.getChildFile ("Contents/Info.plist").existsAsFile())
                {
                    reasonOut = "Directory is not a recognized AudioUnit bundle (missing Contents/Info.plist).";
                    return false;
                }
            }
            else if (extFmt == "LV2")
            {
                if (! file.isDirectory())
                {
                    reasonOut = "LV2 (.lv2) must be a complete bundle directory.";
                    return false;
                }
                if (! file.getChildFile ("manifest.ttl").existsAsFile())
                {
                    reasonOut = "Directory is not a recognized LV2 bundle (missing manifest.ttl).";
                    return false;
                }
            }
            else if (extFmt == "VST3")
            {
                if (file.isDirectory())
                {
                    // A valid VST3 bundle directory contains Contents/ (standard Steinberg bundle layout).
                    if (! file.getChildFile ("Contents").isDirectory())
                    {
                        reasonOut = "Directory ending in .vst3 does not have a valid VST3 Contents/ bundle structure.";
                        return false;
                    }
                }
                else if (! file.existsAsFile())
                {
                    reasonOut = "Target is neither a standalone .vst3 file nor a valid VST3 bundle.";
                    return false;
                }
            }
            else if (extFmt == "CLAP")
            {
                if (file.isDirectory())
                {
                    // macOS CLAP bundle contains Contents/Info.plist or Contents/MacOS.
                    if (! file.getChildFile ("Contents").isDirectory())
                    {
                        reasonOut = "Directory ending in .clap does not have a valid CLAP bundle structure.";
                        return false;
                    }
                }
                else if (! file.existsAsFile())
                {
                    reasonOut = "Target is not a valid standalone .clap file.";
                    return false;
                }
            }

            // Never treat a folder containing nested plugin bundles as a single standalone plugin.
            if (file.isDirectory())
            {
                int binaryModuleCount = 0;
                for (const auto& child : juce::RangedDirectoryIterator (file, true, "*", juce::File::findFilesAndDirectories))
                {
                    const auto cf = child.getFile();
                    if (cf.isDirectory() && pluginFormatOf (cf).isNotEmpty())
                    {
                        reasonOut = "Bundle contains nested plugin bundles; refusing automated file removal.";
                        return false;
                    }
                    const auto ext = cf.getFileExtension().toLowerCase();
                    if (cf.existsAsFile() && (ext == ".vst3" || ext == ".clap"))
                    {
                        ++binaryModuleCount;
                        if (binaryModuleCount > 1)
                        {
                            reasonOut = "Bundle contains multiple plugin module binaries; refusing automated file removal.";
                            return false;
                        }
                    }
                }
            }
            return true;
        }

        juce::String describeBusyConflict (const PluginRemovalBusyState& busy)
        {
            juce::StringArray reasons;
            if (busy.scanning)            reasons.add ("a plugin scan is in progress");
            if (busy.retesting)           reasons.add ("an isolated plugin retest is running");
            if (busy.exporting)           reasons.add ("an audio export is in progress");
            if (busy.freezing)            reasons.add ("a track freeze or render is in progress");
            if (busy.recording)           reasons.add ("recording is active");
            if (busy.playing)             reasons.add ("transport playback is active");
            if (busy.hasOpenEditor)       reasons.add ("the plugin's editor window is open");
            if (busy.hasLoadedInstance()) reasons.add ("the plugin is actively loaded in the open song");
            return reasons.joinIntoString ("; ");
        }

        juce::StringArray findSiblingFormats (const PluginCatalog& catalog, const PluginEntry* entry)
        {
            juce::StringArray siblings;
            if (entry == nullptr)
                return siblings;
            const auto selfKey = normalizePluginPathKey (entry->path);
            const auto selfStem = juce::File (entry->path).getFileNameWithoutExtension().toLowerCase();
            for (const auto& other : catalog.entries())
            {
                if (normalizePluginPathKey (other.path) == selfKey)
                    continue;
                const bool sameName = entry->name.isNotEmpty() && other.name.equalsIgnoreCase (entry->name);
                const bool sameStem = selfStem.isNotEmpty() && juce::File (other.path).getFileNameWithoutExtension().equalsIgnoreCase (selfStem);
                const bool sameVendor = entry->vendor.isEmpty() || other.vendor.isEmpty() || other.vendor.equalsIgnoreCase (entry->vendor);
                if ((sameName || sameStem) && sameVendor && other.format != entry->format)
                    siblings.add (other.format + ": " + other.path);
            }
            return siblings;
        }

        // =====================================================================
        // Real platform OS adapter
        // =====================================================================
#if JUCE_WINDOWS
        class RecycleProgressSink final : public IFileOperationProgressSink
        {
        public:
            bool wouldPermanentlyDelete = false;
            bool recycledItemCreated = false;
            HRESULT itemHr = S_OK;

            HRESULT STDMETHODCALLTYPE QueryInterface (REFIID riid, void** ppv) override
            {
                if (ppv == nullptr)
                    return E_POINTER;
                if (riid == IID_IUnknown || riid == IID_IFileOperationProgressSink)
                {
                    *ppv = static_cast<IFileOperationProgressSink*> (this);
                    AddRef();
                    return S_OK;
                }
                *ppv = nullptr;
                return E_NOINTERFACE;
            }
            ULONG STDMETHODCALLTYPE AddRef() override  { return static_cast<ULONG> (InterlockedIncrement (&refs)); }
            ULONG STDMETHODCALLTYPE Release() override
            {
                const auto c = static_cast<ULONG> (InterlockedDecrement (&refs));
                if (c == 0) delete this;
                return c;
            }

            HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
            HRESULT STDMETHODCALLTYPE FinishOperations (HRESULT) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE PreRenameItem (DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE PostRenameItem (DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE PreMoveItem (DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE PostMoveItem (DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE PreCopyItem (DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE PostCopyItem (DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE PreNewItem (DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE PostNewItem (DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE UpdateProgress (UINT, UINT) override { return S_OK; }
            HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
            HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
            HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }

            HRESULT STDMETHODCALLTYPE PreDeleteItem (DWORD dwFlags, IShellItem*) override
            {
                // Hard guardrail: NEVER permit permanent deletion if Recycle Bin is unavailable.
                if ((dwFlags & TSF_DELETE_RECYCLE_IF_POSSIBLE) == 0)
                {
                    wouldPermanentlyDelete = true;
                    return E_ABORT;
                }
                return S_OK;
            }

            HRESULT STDMETHODCALLTYPE PostDeleteItem (DWORD, IShellItem*, HRESULT hrDelete, IShellItem* psiNewlyCreated) override
            {
                itemHr = hrDelete;
                recycledItemCreated = (psiNewlyCreated != nullptr);
                return S_OK;
            }

        private:
            LONG refs = 1;
        };

        bool isWindowsReparsePoint (const juce::File& f)
        {
            const DWORD attrs = GetFileAttributesW (f.getFullPathName().toWideCharPointer());
            return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        }

        struct KnownVendorManager
        {
            const char* vendorToken;
            const char* managerName;
            const char* relativeExePath;
        };

        const KnownVendorManager knownWindowsManagers[] {
            { "arturia",            "Arturia Software Center",     "Arturia\\Arturia Software Center\\Arturia Software Center.exe" },
            { "native instruments", "Native Access",               "Native Instruments\\Native Access\\Native Access.exe" },
            { "waves",              "Waves Central",               "Waves Central\\Waves Central.exe" },
            { "izotope",            "iZotope Product Portal",      "iZotope\\Product Portal\\iZotope Product Portal.exe" },
            { "xln audio",          "XLN Online Installer",        "XLN Audio\\XLN Online Installer\\XLN Online Installer.exe" },
            { "universal audio",    "UA Connect",                  "Universal Audio\\UA Connect\\UA Connect.exe" },
            { "plugin alliance",    "Plugin Alliance Installation Manager", "Plugin Alliance\\Installation Manager\\Plugin Alliance Installation Manager.exe" }
        };

        bool queryVerifiedRegistryUninstall (const juce::String& productName, const juce::String& vendorName,
                                             const juce::File& pluginFile, juce::String& matchedDisplayName)
        {
            if (productName.trim().length() < 3 || vendorName.trim().length() < 2)
                return false;

            const HKEY roots[] { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER };
            const wchar_t* subKeys[] {
                L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
                L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"
            };

            const auto normProd = productName.trim().toLowerCase();
            const auto normVendor = vendorName.trim().toLowerCase();
            const auto normPluginPath = normalizePluginPathKey (pluginFile.getFullPathName());

            auto readString = [] (HKEY hKey, const wchar_t* valueName) -> juce::String
            {
                wchar_t buf[1024] {};
                DWORD type = 0;
                DWORD bytes = sizeof (buf) - sizeof (wchar_t);
                if (RegQueryValueExW (hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE> (buf), &bytes) == ERROR_SUCCESS
                    && (type == REG_SZ || type == REG_EXPAND_SZ))
                    return juce::String (buf).trim();
                return {};
            };

            for (HKEY root : roots)
            {
                for (const wchar_t* sub : subKeys)
                {
                    HKEY parent = nullptr;
                    if (RegOpenKeyExW (root, sub, 0, KEY_READ, &parent) != ERROR_SUCCESS)
                        continue;
                    DWORD index = 0;
                    wchar_t childName[256] {};
                    DWORD childLen = 256;
                    while (RegEnumKeyExW (parent, index++, childName, &childLen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS)
                    {
                        childLen = 256;
                        HKEY entry = nullptr;
                        if (RegOpenKeyExW (parent, childName, 0, KEY_READ, &entry) != ERROR_SUCCESS)
                            continue;
                        const auto display = readString (entry, L"DisplayName");
                        const auto publisher = readString (entry, L"Publisher");
                        const auto installLoc = readString (entry, L"InstallLocation");
                        RegCloseKey (entry);

                        if (display.isEmpty() || publisher.isEmpty())
                            continue;
                        const bool vendorMatches = publisher.toLowerCase().contains (normVendor) || normVendor.contains (publisher.toLowerCase());
                        const bool productMatches = display.toLowerCase().contains (normProd);
                        const bool locMatches = installLoc.isNotEmpty()
                                                && normPluginPath.startsWith (normalizePluginPathKey (installLoc));
                        // Require verified vendor + exact/contained product match (never guess by vendor or filename alone).
                        if (vendorMatches && (productMatches || locMatches))
                        {
                            matchedDisplayName = display;
                            RegCloseKey (parent);
                            return true;
                        }
                    }
                    RegCloseKey (parent);
                }
            }
            return false;
        }
#endif

        class DefaultPluginRemovalOsAdapter final : public PluginRemovalOsAdapter
        {
        public:
            bool isSymlinkOrRedirected (const juce::File& file, const juce::File& allowedRoot) const override
            {
                if (file == juce::File())
                    return true;

                // Walk from target up to (not past) allowedRoot to ensure no redirected component.
                const auto rootKey = normalizePluginPathKey (allowedRoot.getFullPathName());
                auto cur = file;
                for (int depth = 0; depth < 32; ++depth)
                {
#if JUCE_WINDOWS
                    if (isWindowsReparsePoint (cur))
                        return true;
#else
                    struct stat st {};
                    if (lstat (cur.getFullPathName().toRawUTF8(), &st) == 0 && S_ISLNK (st.st_mode))
                        return true;
#endif
                    if (cur.isSymbolicLink())
                        return true;
                    const auto curKey = normalizePluginPathKey (cur.getFullPathName());
                    if (rootKey.isNotEmpty() && curKey == rootKey)
                        break;
                    const auto parent = cur.getParentDirectory();
                    if (parent == cur)
                        break;
                    cur = parent;
                }

                // Also verify canonical target does not escape the allowed root.
                if (allowedRoot != juce::File())
                {
                    const auto linked = file.getLinkedTarget();
                    if (normalizePluginPathKey (linked.getFullPathName()) != normalizePluginPathKey (file.getFullPathName()))
                        return true;
                    if (! isStrictlyInsideRoot (linked.getFullPathName(), allowedRoot))
                        return true;
                }
                return false;
            }

            bool isProtectedSystemPath (const juce::File& file) const override
            {
                const auto key = normalizePluginPathKey (file.getFullPathName());
                if (key.isEmpty() || key.length() <= 3)
                    return true;
                const auto homeKey = normalizePluginPathKey (juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName());
                if (key == homeKey)
                    return true;

#if JUCE_WINDOWS
                for (const auto* prot : { "c:\\windows", "c:\\program files", "c:\\program files (x86)",
                                          "c:\\program files\\common files",
                                          "c:\\program files\\common files\\vst3",
                                          "c:\\program files\\common files\\clap",
                                          "c:\\programdata" })
                {
                    if (key == prot)
                        return true;
                }
                if (key.startsWith ("c:\\windows\\"))
                    return true;
#elif JUCE_MAC
                for (const auto* prot : { "/system", "/usr", "/bin", "/sbin", "/applications",
                                          "/library", "/library/audio/plug-ins",
                                          "/library/audio/plug-ins/vst3",
                                          "/library/audio/plug-ins/clap",
                                          "/library/audio/plug-ins/components" })
                {
                    if (key == prot)
                        return true;
                }
                if (key.startsWith ("/system/") || key.startsWith ("/usr/"))
                    return true;
#else
                for (const auto* prot : { "/usr", "/bin", "/sbin", "/lib", "/etc", "/var",
                                          "/usr/lib/vst3", "/usr/lib/clap", "/usr/lib/lv2",
                                          "/usr/local/lib/vst3", "/usr/local/lib/clap", "/usr/local/lib/lv2" })
                {
                    if (key == prot)
                        return true;
                }
                if (key.startsWith ("/bin/") || key.startsWith ("/sbin/") || key.startsWith ("/etc/"))
                    return true;
#endif
                return false;
            }

            bool isSharedShellOrMultiProductBundle (const juce::File& file, juce::String& reasonOut) const override
            {
                const auto stem = file.getFileNameWithoutExtension().toLowerCase();
                if (stem.startsWith ("waveshell") || stem.contains ("waveshell") || stem.startsWith ("shell2vst"))
                {
                    reasonOut = "Shared multi-plugin shell container (WaveShell / shell wrapper). Use the vendor manager to uninstall.";
                    return true;
                }
                return false;
            }

            bool supportsRecoverableTrash (const juce::File& file, juce::String& reasonOut) const override
            {
#if JUCE_WINDOWS
                // Network/UNC paths on Windows do not use the local Recycle Bin.
                const auto full = file.getFullPathName();
                if (full.startsWith ("\\\\"))
                {
                    reasonOut = "Network paths cannot be moved to the Windows Recycle Bin safely. Use Reveal instead.";
                    return false;
                }
                if (full.length() >= 3 && full[1] == ':')
                {
                    const juce::String root = full.substring (0, 3);
                    const UINT driveType = GetDriveTypeW (root.toWideCharPointer());
                    if (driveType == DRIVE_REMOTE || driveType == DRIVE_CDROM || driveType == DRIVE_UNKNOWN || driveType == DRIVE_NO_ROOT_DIR)
                    {
                        reasonOut = "This drive does not support recoverable Recycle Bin removal. Use Reveal instead.";
                        return false;
                    }
                }
                return true;
#elif JUCE_MAC
                juce::ignoreUnused (file, reasonOut);
                return true;
#else
                const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
                if (! home.isDirectory())
                {
                    reasonOut = "Desktop Trash is unavailable on this Linux environment. Use Reveal instead.";
                    return false;
                }
                juce::ignoreUnused (file);
                return true;
#endif
            }

            FileIdentity inspectFileIdentity (const juce::File& file) const override
            {
                return computePluginFileIdentity (file);
            }

            UninstallInfo detectUninstallInfo (const juce::File& file, const PluginEntry* entry) const override
            {
                UninstallInfo info;
#if JUCE_WINDOWS
                const auto vendor = entry != nullptr ? entry->vendor.trim() : juce::String();
                const auto prodName = entry != nullptr ? entry->name.trim() : file.getFileNameWithoutExtension();

                // 1. Check trusted vendor manager executables in %ProgramFiles% when vendor matches.
                if (vendor.isNotEmpty())
                {
                    const auto lowVendor = vendor.toLowerCase();
                    const juce::File pf64 (juce::SystemStats::getEnvironmentVariable ("ProgramFiles", "C:\\Program Files"));
                    const juce::File pf32 (juce::SystemStats::getEnvironmentVariable ("ProgramFiles(x86)", "C:\\Program Files (x86)"));
                    for (const auto& vm : knownWindowsManagers)
                    {
                        if (! lowVendor.contains (vm.vendorToken))
                            continue;
                        for (const auto& base : { pf64, pf32 })
                        {
                            const auto exe = base.getChildFile (vm.relativeExePath);
                            if (exe.existsAsFile())
                            {
                                info.method = UninstallMethod::vendorManager;
                                info.displayName = vm.managerName;
                                info.targetCommandOrId = exe.getFullPathName();
                                info.installerManaged = true;
                                info.affectsMultipleProducts = true;
                                info.launcherDescription = "Opens " + info.displayName + " so you can uninstall this product cleanly.";
                                info.suiteWarning = "Uninstalling through " + info.displayName + " may remove multiple plugin formats (VST3/CLAP/AAX) or related products in the same vendor suite.";
                                return info;
                            }
                        }
                    }
                }

                // 2. Check Windows Uninstall Registry (read-only) for verified product + publisher match.
                juce::String regDisplayName;
                if (queryVerifiedRegistryUninstall (prodName, vendor, file, regDisplayName))
                {
                    info.method = UninstallMethod::osPackage;
                    info.displayName = "Windows Installed Apps (" + regDisplayName + ")";
                    info.targetCommandOrId = "ms-settings:appsfeatures";
                    info.installerManaged = true;
                    info.affectsMultipleProducts = regDisplayName.toLowerCase().contains ("bundle")
                                                   || regDisplayName.toLowerCase().contains ("collection")
                                                   || regDisplayName.toLowerCase().contains ("suite");
                    info.launcherDescription = "Verified installer record \"" + regDisplayName + "\". Opens Windows Installed Apps so you can uninstall safely without elevation from Mr Music Studio.";
                    info.suiteWarning = "Running the vendor uninstaller from Windows Installed Apps may remove multiple plugin formats or shared components belonging to \"" + regDisplayName + "\".";
                    return info;
                }

                // 3. Fallback when exact installer association is uncertain: never guess!
                info.method = UninstallMethod::osInstalledApps;
                info.displayName = "Windows Installed Apps";
                info.targetCommandOrId = "ms-settings:appsfeatures";
                info.installerManaged = false;
                info.launcherDescription = "Exact vendor uninstaller could not be verified automatically. Opens Windows Installed Apps so you can locate and uninstall it yourself.";
                info.suiteWarning = "An external uninstaller may affect multiple plugin formats or an entire product suite.";
                return info;
#elif JUCE_MAC
                juce::ignoreUnused (file, entry);
                info.method = UninstallMethod::osInstalledApps;
                info.displayName = "Finder / Vendor Uninstaller";
                info.targetCommandOrId = "/Applications";
                info.launcherDescription = "Opens Applications in Finder so you can run the vendor's official uninstaller or software manager.";
                info.suiteWarning = "A vendor uninstaller may remove multiple plugin formats (AU, VST3, CLAP) or shared suite components.";
                return info;
#else
                juce::ignoreUnused (file, entry);
                info.method = UninstallMethod::osInstalledApps;
                info.displayName = "System Package Manager / Vendor Uninstaller";
                info.launcherDescription = "Remove installer-managed packages through your distribution's package manager or the vendor's uninstaller.";
                info.suiteWarning = "Package removal may affect multiple plugin formats or shared packages.";
                return info;
#endif
            }

            TrashResult moveToTrash (const juce::File& file) const override
            {
                TrashResult res;
#if JUCE_WINDOWS
                const HRESULT hrInit = CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
                const bool shouldUninit = SUCCEEDED (hrInit);

                IFileOperation* op = nullptr;
                HRESULT hr = CoCreateInstance (CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS (&op));
                if (FAILED (hr) || op == nullptr)
                {
                    if (shouldUninit) CoUninitialize();
                    res.outcome = TrashOutcome::failed;
                    res.platformCode = static_cast<int> (hr);
                    res.detail = "Could not initialize Windows IFileOperation.";
                    return res;
                }

                auto* sink = new RecycleProgressSink();
                DWORD cookie = 0;
                (void) op->Advise (sink, &cookie);

                const DWORD flags = FOFX_RECYCLEONDELETE | FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT | FOFX_EARLYFAILURE;
                hr = op->SetOperationFlags (flags);
                IShellItem* item = nullptr;
                if (SUCCEEDED (hr))
                    hr = SHCreateItemFromParsingName (file.getFullPathName().toWideCharPointer(), nullptr, IID_PPV_ARGS (&item));
                if (SUCCEEDED (hr) && item != nullptr)
                    hr = op->DeleteItem (item, nullptr);
                if (SUCCEEDED (hr))
                    hr = op->PerformOperations();

                BOOL anyAborted = FALSE;
                (void) op->GetAnyOperationsAborted (&anyAborted);
                res.anyOperationsAborted = (anyAborted != FALSE);

                if (item != nullptr) item->Release();
                if (cookie != 0) (void) op->Unadvise (cookie);
                op->Release();

                const bool wouldNuke = sink->wouldPermanentlyDelete;
                const HRESULT itemHr = sink->itemHr;
                sink->Release();
                if (shouldUninit) CoUninitialize();

                if (wouldNuke)
                {
                    res.outcome = TrashOutcome::unavailable;
                    res.detail = "Windows Recycle Bin is unavailable for this path; refused to permanently delete the file.";
                    return res;
                }
                if (res.anyOperationsAborted)
                {
                    res.outcome = TrashOutcome::aborted;
                    res.platformCode = static_cast<int> (hr);
                    res.detail = "Windows reported that the Recycle Bin operation was aborted or cancelled.";
                    return res;
                }
                if (FAILED (hr) || FAILED (itemHr))
                {
                    const HRESULT eff = FAILED (itemHr) ? itemHr : hr;
                    res.platformCode = static_cast<int> (eff);
                    if (eff == HRESULT_FROM_WIN32 (ERROR_CANCELLED))
                    {
                        res.outcome = TrashOutcome::cancelled;
                        res.detail = "Move to Recycle Bin was cancelled.";
                    }
                    else if (eff == HRESULT_FROM_WIN32 (ERROR_SHARING_VIOLATION)
                             || eff == HRESULT_FROM_WIN32 (ERROR_LOCK_VIOLATION))
                    {
                        res.outcome = TrashOutcome::locked;
                        res.detail = "The plugin file is currently in use or locked by another process.";
                    }
                    else
                    {
                        res.outcome = TrashOutcome::failed;
                        res.detail = "Windows Recycle Bin operation failed (HRESULT 0x" + juce::String::toHexString (static_cast<int> (eff)) + ").";
                    }
                    return res;
                }
                if (file.exists())
                {
                    res.outcome = TrashOutcome::failed;
                    res.detail = "Recycle Bin call returned without error, but the file still exists on disk.";
                    return res;
                }
                res.outcome = TrashOutcome::movedToTrash;
                res.detail = "Moved to the Windows Recycle Bin.";
                return res;
#else
                if (! file.exists())
                {
                    res.outcome = TrashOutcome::failed;
                    res.detail = "Target file no longer exists.";
                    return res;
                }
                if (! file.moveToTrash())
                {
                    res.outcome = TrashOutcome::unavailable;
                    res.detail = "Could not move file to the operating system Trash. Use Reveal instead.";
                    return res;
                }
                if (file.exists())
                {
                    res.outcome = TrashOutcome::failed;
                    res.detail = "Trash operation did not remove the file from its original location.";
                    return res;
                }
                res.outcome = TrashOutcome::movedToTrash;
                res.detail = "Moved to the operating system Trash.";
                return res;
#endif
            }

            UninstallLaunchResult openUninstallWorkflow (const UninstallInfo& info) const override
            {
                UninstallLaunchResult out;
                if (info.method == UninstallMethod::none || info.targetCommandOrId.isEmpty())
                {
                    out.opened = false;
                    out.detail = "No external uninstall interface is configured on this platform. Use Reveal or your system package manager.";
                    return out;
                }
#if JUCE_WINDOWS
                if (info.method == UninstallMethod::vendorManager)
                {
                    const juce::File exe (info.targetCommandOrId);
                    if (! exe.existsAsFile())
                    {
                        out.opened = false;
                        out.detail = "Vendor manager executable was not found: " + exe.getFullPathName();
                        return out;
                    }
                    const HINSTANCE r = ShellExecuteW (nullptr, L"open", exe.getFullPathName().toWideCharPointer(), nullptr, nullptr, SW_SHOWNORMAL);
                    out.opened = reinterpret_cast<INT_PTR> (r) > 32;
                    out.detail = out.opened ? ("Opened " + info.displayName + ".")
                                            : ("Could not launch " + info.displayName + ".");
                    return out;
                }
                // Trusted Windows Installed Apps URI only — never an arbitrary plugin/cache command!
                const HINSTANCE r = ShellExecuteW (nullptr, L"open", L"ms-settings:appsfeatures", nullptr, nullptr, SW_SHOWNORMAL);
                out.opened = reinterpret_cast<INT_PTR> (r) > 32;
                out.detail = out.opened ? "Opened Windows Installed Apps."
                                        : "Could not open Windows Installed Apps.";
                return out;
#elif JUCE_MAC
                const juce::File apps ("/Applications");
                out.opened = apps.startAsProcess();
                out.detail = out.opened ? "Opened /Applications in Finder." : "Could not open /Applications.";
                return out;
#else
                out.opened = false;
                out.detail = "Please use your Linux package manager or vendor uninstaller, then click Check again.";
                return out;
#endif
            }

            bool isFileLocked (const juce::File& file) const override
            {
                if (! file.existsAsFile())
                    return false;
#if JUCE_WINDOWS
                HANDLE h = CreateFileW (file.getFullPathName().toWideCharPointer(),
                                        GENERIC_READ | DELETE,
                                        0, // exclusive share check
                                        nullptr,
                                        OPEN_EXISTING,
                                        FILE_ATTRIBUTE_NORMAL,
                                        nullptr);
                if (h == INVALID_HANDLE_VALUE)
                {
                    const DWORD err = GetLastError();
                    return err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION;
                }
                CloseHandle (h);
                return false;
#else
                return false;
#endif
            }

            juce::String trashDisplayName() const override
            {
#if JUCE_WINDOWS
                return "Recycle Bin";
#else
                return "Trash";
#endif
            }
        };
    }

    const PluginRemovalOsAdapter& PluginRemovalOsAdapter::platformDefault()
    {
        static const DefaultPluginRemovalOsAdapter instance;
        return instance;
    }

    FileIdentity computePluginFileIdentity (const juce::File& file)
    {
        FileIdentity id;
        id.exists = file.exists();
        if (! id.exists)
            return id;
        id.canonicalPath = file.getLinkedTarget().getFullPathName();
        id.isDirectory = file.isDirectory();
        if (! id.isDirectory)
        {
            id.entryCount = 1;
            id.size = file.getSize();
            id.modifiedMs = file.getLastModificationTime().toMilliseconds();
            return id;
        }
        // Aggregate regular files inside the bundle using authoritative MFT file metadata
        // (avoids NTFS lazy directory-index timestamp drift and catches nested binary swaps).
        juce::int64 totalBytes = 0;
        juce::int64 maxMod = 0;
        int files = 0;
        for (const auto& entry : juce::RangedDirectoryIterator (file, true, "*", juce::File::findFiles))
        {
            const auto cf = entry.getFile();
            ++files;
            totalBytes += cf.getSize();
            maxMod = std::max (maxMod, cf.getLastModificationTime().toMilliseconds());
        }
        id.entryCount = files;
        id.size = totalBytes;
        id.modifiedMs = files > 0 ? maxMod : file.getLastModificationTime().toMilliseconds();
        return id;
    }

    bool isBuiltInPluginIdentifierOrPath (const juce::String& pathOrId)
    {
        const auto trimmed = pathOrId.trim();
        if (trimmed.isEmpty())
            return true;
        if (trimmed.startsWithIgnoreCase ("builtin:") || trimmed.startsWithIgnoreCase ("mr:"))
            return true;
        if (dsp::effectTypeFromString (trimmed.toStdString()).has_value())
            return true;
        for (const auto type : dsp::allEffectTypes)
            if (trimmed.equalsIgnoreCase (dsp::displayName (type)))
                return true;
        return false;
    }

    bool isGenuineValidationFailure (ProbeOutcome outcome) noexcept
    {
        return outcome == ProbeOutcome::validationError
               || outcome == ProbeOutcome::crash
               || outcome == ProbeOutcome::timeout;
    }

    juce::String removalActionName (PluginRemovalAction action)
    {
        switch (action)
        {
            case PluginRemovalAction::uninstall:      return "uninstall";
            case PluginRemovalAction::moveToTrash:    return "trash";
            case PluginRemovalAction::removeFromList: return "catalog_remove";
        }
        return "unknown";
    }

    PluginRemovalEligibility evaluatePluginRemovalEligibility (
        const PluginEntry* entry,
        const PluginPolicyEntry& policyEntry,
        const juce::Array<juce::File>& configuredRoots,
        const std::vector<ScanRootStatus>& lastScanRoots,
        bool lastScanTruncated,
        const PluginCatalog& catalog,
        const PluginRemovalBusyState& busy,
        const PluginRemovalOsAdapter& os)
    {
        PluginRemovalEligibility out;
        out.path = entry != nullptr ? entry->path : policyEntry.path;
        out.stableId = (entry != nullptr && entry->stableId.isNotEmpty()) ? entry->stableId : policyEntry.stableId;
        out.presentInCatalog = (entry != nullptr);
        out.songSlots = busy.songSlots;
        out.siblingFormatPaths = findSiblingFormats (catalog, entry);

        const juce::File file (out.path);
        out.name = (entry != nullptr && entry->name.isNotEmpty()) ? entry->name
                                                                  : (file.getFileNameWithoutExtension().isNotEmpty() ? file.getFileNameWithoutExtension() : juce::String ("Unknown"));
        out.vendor = (entry != nullptr && entry->vendor.isNotEmpty()) ? entry->vendor : juce::String ("Unknown");
        out.version = (entry != nullptr && entry->version.isNotEmpty()) ? entry->version : juce::String ("Unknown");
        out.format = (entry != nullptr && entry->format.isNotEmpty()) ? entry->format : pluginFormatOf (file);
        if (out.format.isEmpty())
            out.format = "Unknown";

        // 1. Out-of-scope built-in plugins
        if (isBuiltInPluginIdentifierOrPath (out.path) || (entry == nullptr && policyEntry.path.isEmpty()))
        {
            out.ineligibleReason = "Built-in Mr plugins cannot be removed or uninstalled.";
            return out;
        }

        // 2. Detected-only / unsupported formats (e.g., AAX)
        if ((entry != nullptr && entry->isUnsupportedFormat()) || isDetectedOnlyPluginFormat (file) || ! isSupportedRemovableFormat (out.format))
        {
            out.statusKey = "unsupported";
            out.statusLabel = "Unsupported";
            out.ineligibleReason = "Unsupported or detected-only plugin formats (such as AAX) are excluded from automated removal.";
            return out;
        }

        // 3. Determine containing root & disk presence vs offline/uncertain root
        const auto containingRoot = findContainingRoot (out.path, configuredRoots);
        bool rootConnected = containingRoot != juce::File() && containingRoot.isDirectory() && containingRoot.hasReadAccess();
        if (! lastScanRoots.empty() && containingRoot != juce::File())
        {
            const auto rk = normalizePluginPathKey (containingRoot.getFullPathName());
            for (const auto& sr : lastScanRoots)
                if (normalizePluginPathKey (sr.folder.getFullPathName()) == rk)
                {
                    rootConnected = rootConnected && sr.exists && sr.readable;
                    break;
                }
        }
        out.capturedIdentity = os.inspectFileIdentity (file);
        const bool existsOnDisk = out.capturedIdentity.exists;

        if (! existsOnDisk)
        {
            if (rootConnected && ! lastScanTruncated)
                out.missingConfirmedOnDisk = true;
            else
                out.rootOfflineOrUncertain = true;
        }

        // 4. Classify underlying status & eligibility (ADR-0149 Addendum Section 1)
        const bool isQuarantined = policyEntry.quarantined;
        const bool isDisabled = policyEntry.disabled;
        const bool isGenuineFailure = entry != nullptr && ! entry->usable() && entry->presentOnDisk
                                      && isGenuineValidationFailure (entry->outcome);
        const bool isNonPluginScanFailure = entry != nullptr && ! entry->usable()
                                            && (entry->outcome == ProbeOutcome::cancelled
                                                || entry->outcome == ProbeOutcome::scannerLaunchFailed);

        if (isQuarantined)
        {
            out.statusKey = "quarantined";
            out.statusLabel = "Quarantined";
            out.failureOrQuarantineReason = policyEntry.quarantineDetail.isNotEmpty()
                                                ? policyEntry.quarantineDetail
                                                : quarantineReasonLabel (policyEntry.quarantineReason);
        }
        else if (isDisabled)
        {
            out.statusKey = "disabled";
            out.statusLabel = "Disabled";
            out.failureOrQuarantineReason = "Disabled by user.";
        }
        else if (! existsOnDisk || (entry != nullptr && ! entry->presentOnDisk))
        {
            out.statusKey = "missing";
            out.statusLabel = "Missing";
            out.failureOrQuarantineReason = out.missingConfirmedOnDisk
                                                ? "Installation file is absent from a connected scan folder."
                                                : "Scan folder is offline, unreadable, or the last scan was truncated. Reconnect and rescan.";
        }
        else if (isGenuineFailure)
        {
            out.statusKey = "failed";
            out.statusLabel = "Failed";
            out.failureOrQuarantineReason = entry->error.isNotEmpty() ? entry->error : juce::String ("Plugin failed isolated validation.");
        }
        else if (isNonPluginScanFailure)
        {
            out.statusKey = "failed";
            out.statusLabel = "Scan incomplete";
            out.failureOrQuarantineReason = entry->error.isNotEmpty() ? entry->error : juce::String ("Scanner did not complete validation.");
            out.ineligibleReason = "Scanner launch failures and cancelled scans are not evidence of a bad plugin. Use Retest in isolation instead.";
            return out;
        }
        else if (policyEntry.hidden)
        {
            out.statusKey = "hidden";
            out.statusLabel = "Hidden";
            out.ineligibleReason = "Hidden-only plugins cannot be removed. Disable the plugin first if you want to remove it.";
            return out;
        }
        else
        {
            out.statusKey = "ready";
            out.statusLabel = "Ready";
            out.ineligibleReason = "Ready plugins cannot be removed directly. Disable the plugin first if you want to remove it.";
            return out;
        }

        // If missing and root is offline/uncertain (and NOT disabled/quarantined), block automatic/list cleanup!
        if (! isQuarantined && ! isDisabled && ! isGenuineFailure && out.rootOfflineOrUncertain)
        {
            out.ineligibleReason = "The plugin's scan folder is offline or unreadable. Reconnect the drive and rescan before removing.";
            return out;
        }

        // 5. Inspect runtime busy / in-use conflicts
        const auto busyDesc = describeBusyConflict (busy);
        if (busyDesc.isNotEmpty())
        {
            out.inUseBlocked = true;
            out.inUseReason = "Cannot modify plugin files while " + busyDesc + ". Stop active tasks or release the loaded instance first.";
        }

        // 6. Detect vendor/OS uninstall metadata (read-only; never executes the plugin binary!)
        if (isQuarantined || isDisabled || isGenuineFailure)
            out.uninstallInfo = os.detectUninstallInfo (file, entry);

        // 7. Action C: Remove from list (catalog entry only)
        if (! out.presentInCatalog)
        {
            out.catalogRemoveBlockedReason = "Entry is already absent from the active plugin catalog.";
        }
        else if (busy.scanning || busy.retesting || busy.exporting || busy.freezing)
        {
            out.catalogRemoveBlockedReason = "Wait for the active scan, retest, export or freeze to finish before changing the plugin list.";
        }
        else if (out.rootOfflineOrUncertain && ! isQuarantined && ! isDisabled)
        {
            out.catalogRemoveBlockedReason = "Scan folder is offline or unreadable. Reconnect and rescan instead.";
        }
        else
        {
            out.canRemoveFromList = true;
        }

        // 8. Action A: Uninstall (for Disabled, genuine Failed, or Quarantined)
        if (! (isQuarantined || isDisabled || isGenuineFailure))
        {
            out.uninstallBlockedReason = "Confirmed missing entries only support removing the stale catalog record.";
        }
        else if (out.inUseBlocked)
        {
            out.uninstallBlockedReason = out.inUseReason;
        }
        else if (out.uninstallInfo.method == UninstallMethod::none)
        {
            out.uninstallBlockedReason = "No supported external uninstall interface on this system. Use Reveal instead.";
        }
        else
        {
            out.canUninstall = true;
        }

        // 9. Action B: Move to Recycle Bin / Trash (strict standalone safety checks)
        if (! (isQuarantined || isDisabled || isGenuineFailure))
        {
            out.trashBlockedReason = "File is already missing on disk; use Remove from list instead.";
        }
        else if (! existsOnDisk)
        {
            out.trashBlockedReason = "Plugin file is not currently present on disk.";
        }
        else if (out.inUseBlocked)
        {
            out.trashBlockedReason = out.inUseReason;
        }
        else if (! out.presentInCatalog)
        {
            out.trashBlockedReason = "Only verified catalog entries can be moved to " + os.trashDisplayName() + ".";
        }
        else if (isRootItselfOrAncestor (out.path, configuredRoots) || containingRoot == juce::File())
        {
            out.trashBlockedReason = "Target is outside configured plugin scan folders or is a scan root itself. Use Uninstall or Reveal instead.";
        }
        else if (os.isProtectedSystemPath (file))
        {
            out.trashBlockedReason = "Target is a protected system location and cannot be moved.";
        }
        else if (os.isSymlinkOrRedirected (file, containingRoot))
        {
            out.trashBlockedReason = "Target is a symbolic link, junction, or redirected path. Use Reveal instead.";
        }
        else if (out.uninstallInfo.installerManaged || out.uninstallInfo.affectsMultipleProducts)
        {
            out.trashBlockedReason = "This installation is managed by an installer or product suite (" + out.uninstallInfo.displayName + "). Use Uninstall instead.";
        }
        else
        {
            juce::String reason;
            if (os.isSharedShellOrMultiProductBundle (file, reason))
                out.trashBlockedReason = reason;
            else if (! hasRecognizedPluginStructure (file, out.format, reason))
                out.trashBlockedReason = reason;
            else if (! os.supportsRecoverableTrash (file, reason))
                out.trashBlockedReason = reason;
            else
                out.canMoveToTrash = true;
        }

        out.eligibleForAnyRemoval = out.canUninstall || out.canMoveToTrash || out.canRemoveFromList;
        return out;
    }

    PluginRemovalResult executePluginRemoval (
        PluginRemovalAction action,
        const PluginRemovalEligibility& prechecked,
        const juce::Array<juce::File>& configuredRoots,
        const std::vector<ScanRootStatus>& lastScanRoots,
        bool lastScanTruncated,
        PluginCatalog& catalog,
        PluginPolicy& policy,
        const PluginRemovalBusyState& busy,
        const PluginRemovalOsAdapter& os,
        const std::function<juce::Result()>& saveCatalogFn,
        const std::function<juce::Result()>& savePolicyFn)
    {
        PluginRemovalResult res;
        res.action = action;
        res.uninstallInfo = prechecked.uninstallInfo;

        auto makeRecord = [&] (const juce::String& resultStr, const juce::String& detailStr)
        {
            PluginRemovalRecord rec;
            rec.action = removalActionName (action);
            rec.path = prechecked.path;
            rec.name = prechecked.name;
            rec.vendor = prechecked.vendor;
            rec.format = prechecked.format;
            rec.stableId = prechecked.stableId;
            rec.result = resultStr;
            rec.detail = detailStr;
            policy.recordRemoval (std::move (rec));
            if (savePolicyFn)
                (void) savePolicyFn();
        };

        // Re-evaluate immediately before acting (stale selection, live conflict, or replacement guard).
        const auto* liveEntry = catalog.find (prechecked.path);
        const auto livePolicy = policy.entryFor (prechecked.path, prechecked.stableId);
        const auto fresh = evaluatePluginRemovalEligibility (liveEntry, livePolicy, configuredRoots,
                                                             lastScanRoots, lastScanTruncated, catalog, busy, os);

        if (! fresh.eligibleForAnyRemoval)
        {
            res.status = RemovalStatus::blockedNotEligible;
            res.summary = "Removal blocked for " + prechecked.name + ".";
            res.detail = fresh.ineligibleReason.isNotEmpty() ? fresh.ineligibleReason : juce::String ("Plugin is no longer eligible for removal.");
            makeRecord ("blocked", res.detail);
            return res;
        }

        // ----------------------------------------------------------------- Action C: Remove from list
        if (action == PluginRemovalAction::removeFromList)
        {
            if (! fresh.canRemoveFromList)
            {
                res.status = fresh.inUseBlocked ? RemovalStatus::blockedInUse : RemovalStatus::blockedNotEligible;
                res.summary = "Cannot remove " + fresh.name + " from the plugin list right now.";
                res.detail = fresh.catalogRemoveBlockedReason;
                makeRecord ("blocked", res.detail);
                return res;
            }

            const bool removed = catalog.removeEntry (fresh.path);
            if (! removed)
            {
                res.status = RemovalStatus::failed;
                res.summary = fresh.name + " was already absent from the plugin list.";
                res.detail = "No catalog entry matched " + fresh.path + ".";
                return res;
            }

            // Preserve durable quarantine / disabled / collection policy while hiding stale active cards.
            if (policy.isQuarantined (fresh.path, fresh.stableId) || policy.isDisabled (fresh.path, fresh.stableId))
                policy.setRemovedFromCatalog (fresh.path, true, fresh.stableId);

            res.catalogUpdated = true;
            if (saveCatalogFn)
            {
                if (const auto r = saveCatalogFn(); r.failed())
                {
                    res.status = RemovalStatus::failed;
                    res.catalogPersistenceFailed = true;
                    res.summary = "Removed " + fresh.name + " from the list, but saving plugin-cache.json failed.";
                    res.detail = r.getErrorMessage();
                    makeRecord ("failed", res.detail);
                    return res;
                }
            }

            res.status = RemovalStatus::succeeded;
            res.summary = "Removed " + fresh.name + " from the plugin list. Files on disk and safety records were kept.";
            res.detail = "A later scan can rediscover this installation if the file remains in a scanned folder.";
            makeRecord ("succeeded", res.summary);
            return res;
        }

        // ----------------------------------------------------------------- Action A: Uninstall
        if (action == PluginRemovalAction::uninstall)
        {
            if (! fresh.canUninstall)
            {
                res.status = fresh.inUseBlocked ? RemovalStatus::blockedInUse : RemovalStatus::blockedNotEligible;
                res.summary = "Cannot open uninstall for " + fresh.name + ".";
                res.detail = fresh.uninstallBlockedReason;
                makeRecord ("blocked", res.detail);
                return res;
            }

            const auto launch = os.openUninstallWorkflow (fresh.uninstallInfo);
            res.uninstallInfo = fresh.uninstallInfo;
            if (launch.cancelled)
            {
                res.status = RemovalStatus::cancelled;
                res.summary = "Uninstall was cancelled for " + fresh.name + ".";
                res.detail = launch.detail;
                makeRecord ("cancelled", res.detail);
                return res;
            }
            if (! launch.opened)
            {
                res.status = RemovalStatus::failed;
                res.summary = "Could not open the uninstall workflow for " + fresh.name + ".";
                res.detail = launch.detail;
                makeRecord ("failed", res.detail);
                return res;
            }

            // Opening the external workflow is NEVER reported as "Uninstalled".
            res.status = RemovalStatus::uninstallOpened;
            res.summary = "Uninstall opened (" + fresh.uninstallInfo.displayName + ") for " + fresh.name + ". Click Check again after finishing.";
            res.detail = launch.detail;
            makeRecord ("opened", res.summary);
            return res;
        }

        // ----------------------------------------------------------------- Action B: Move to Recycle Bin / Trash
        if (! fresh.canMoveToTrash)
        {
            res.status = fresh.inUseBlocked ? RemovalStatus::blockedInUse
                       : fresh.trashBlockedReason.containsIgnoreCase ("Recycle Bin") || fresh.trashBlockedReason.containsIgnoreCase ("Trash")
                             ? RemovalStatus::trashUnavailable
                             : RemovalStatus::blockedUnsafeTarget;
            res.summary = "Cannot move " + fresh.name + " to " + os.trashDisplayName() + ".";
            res.detail = fresh.trashBlockedReason;
            makeRecord ("blocked", res.detail);
            return res;
        }

        // Revalidate filesystem identity & content stamp immediately before trashing.
        if (! prechecked.capturedIdentity.matches (fresh.capturedIdentity))
        {
            res.status = RemovalStatus::abortedTargetChanged;
            res.summary = "Aborted moving " + fresh.name + " because the file changed on disk before confirmation.";
            res.detail = "Rescan or reopen details to verify the current file before retrying.";
            makeRecord ("blocked", res.detail);
            return res;
        }

        const juce::File target (fresh.path);
        if (os.isFileLocked (target))
        {
            res.status = RemovalStatus::blockedInUse;
            res.summary = "Cannot move " + fresh.name + " because the file is locked by another process.";
            res.detail = "Close any host or process using " + fresh.path + " and try again.";
            makeRecord ("blocked", res.detail);
            return res;
        }

        const auto trashRes = os.moveToTrash (target);
        if (trashRes.anyOperationsAborted || trashRes.outcome == TrashOutcome::cancelled || trashRes.outcome == TrashOutcome::aborted)
        {
            res.status = RemovalStatus::cancelled;
            res.summary = "Move to " + os.trashDisplayName() + " was cancelled or aborted for " + fresh.name + ".";
            res.detail = trashRes.detail;
            makeRecord ("cancelled", res.detail);
            return res;
        }
        if (trashRes.outcome == TrashOutcome::unavailable)
        {
            res.status = RemovalStatus::trashUnavailable;
            res.summary = os.trashDisplayName() + " is unavailable for " + fresh.name + ". File was not deleted.";
            res.detail = trashRes.detail + " Use Reveal to inspect it manually.";
            makeRecord ("failed", res.detail);
            return res;
        }
        if (trashRes.outcome == TrashOutcome::locked)
        {
            res.status = RemovalStatus::blockedInUse;
            res.summary = fresh.name + " is locked and could not be moved to " + os.trashDisplayName() + ".";
            res.detail = trashRes.detail;
            makeRecord ("blocked", res.detail);
            return res;
        }
        if (trashRes.outcome != TrashOutcome::movedToTrash)
        {
            res.status = RemovalStatus::failed;
            res.summary = "Failed to move " + fresh.name + " to " + os.trashDisplayName() + ".";
            res.detail = trashRes.detail;
            makeRecord ("failed", res.detail);
            return res;
        }

        // Verify post-condition on disk.
        res.fileRemovedFromDisk = true;
        res.catalogUpdated = catalog.removeEntry (fresh.path);
        if (policy.isQuarantined (fresh.path, fresh.stableId) || policy.isDisabled (fresh.path, fresh.stableId))
            policy.setRemovedFromCatalog (fresh.path, true, fresh.stableId);

        if (saveCatalogFn)
        {
            if (const auto saveRes = saveCatalogFn(); saveRes.failed())
            {
                res.status = RemovalStatus::catalogSaveFailedAfterMove;
                res.catalogPersistenceFailed = true;
                res.summary = fresh.name + " was moved to " + os.trashDisplayName() + ", but saving the plugin catalog failed. Click Refresh to sync.";
                res.detail = saveRes.getErrorMessage();
                makeRecord ("succeeded", "Moved to " + os.trashDisplayName() + "; catalog save failed: " + res.detail);
                return res;
            }
        }

        res.status = RemovalStatus::succeeded;
        res.summary = "Moved " + fresh.name + " (" + fresh.format + ") to " + os.trashDisplayName() + ". Restore it via the OS and rescan if needed.";
        res.detail = "Existing project settings, automation and safety records were preserved. Restoring the file will not clear disabled or quarantine flags.";
        makeRecord ("succeeded", res.summary);
        return res;
    }

    UninstallReconcileReport reconcileAfterUninstall (
        const juce::StringArray& pathsToCheck,
        const juce::Array<juce::File>& configuredRoots,
        PluginCatalog& catalog,
        PluginPolicy& policy,
        const PluginRemovalOsAdapter& os,
        const std::function<juce::Result()>& saveCatalogFn,
        const std::function<juce::Result()>& savePolicyFn)
    {
        UninstallReconcileReport report;
        std::set<juce::String> seen;

        int absentCount = 0, stillCount = 0, pendingCount = 0, unavailCount = 0;

        for (const auto& p : pathsToCheck)
        {
            const auto key = normalizePluginPathKey (p);
            if (key.isEmpty() || ! seen.insert (key).second)
                continue;

            const auto* entry = catalog.find (p);
            const juce::File file (p);
            const auto containingRoot = findContainingRoot (p, configuredRoots);

            UninstallReconcileEntry item;
            item.path = p;
            item.name = (entry != nullptr && entry->name.isNotEmpty()) ? entry->name : file.getFileNameWithoutExtension();
            item.format = (entry != nullptr && entry->format.isNotEmpty()) ? entry->format : pluginFormatOf (file);

            const bool rootAvailable = containingRoot != juce::File()
                                       && containingRoot.isDirectory()
                                       && containingRoot.hasReadAccess();
            const auto id = os.inspectFileIdentity (file);

            if (! rootAvailable)
            {
                item.state = ReconcileState::unavailable;
                item.detail = "Scan folder is offline or unreadable; status could not be confirmed.";
                ++unavailCount;
            }
            else if (! id.exists)
            {
                item.state = ReconcileState::confirmedAbsent;
                item.detail = "This path is no longer present on disk. Other vendor support files or formats may still exist.";
                ++absentCount;
                if (catalog.removeEntry (p))
                    report.catalogChanged = true;
                const auto sid = entry != nullptr ? entry->stableId : juce::String();
                if (policy.isQuarantined (p, sid) || policy.isDisabled (p, sid))
                    policy.setRemovedFromCatalog (p, true, sid);
            }
            else if (os.isFileLocked (file))
            {
                item.state = ReconcileState::removalPending;
                item.detail = "Installation is still present and currently locked (uninstall may still be running or require closing another host).";
                ++pendingCount;
            }
            else
            {
                item.state = ReconcileState::stillInstalled;
                item.detail = "Installation is still present on disk.";
                ++stillCount;
            }

            PluginRemovalRecord rec;
            rec.action = "reconcile";
            rec.path = item.path;
            rec.name = item.name;
            rec.vendor = entry != nullptr ? entry->vendor : juce::String();
            rec.format = item.format;
            rec.stableId = entry != nullptr ? entry->stableId : juce::String();
            rec.result = item.state == ReconcileState::confirmedAbsent ? "absent"
                       : item.state == ReconcileState::removalPending  ? "pending"
                       : item.state == ReconcileState::unavailable     ? "unavailable"
                                                                       : "still_installed";
            rec.detail = item.detail;
            policy.recordRemoval (std::move (rec));
            report.items.push_back (std::move (item));
        }

        if (report.catalogChanged && saveCatalogFn)
            (void) saveCatalogFn();
        if (savePolicyFn)
            (void) savePolicyFn();

        juce::StringArray parts;
        if (absentCount > 0)  parts.add (juce::String (absentCount) + " confirmed absent");
        if (stillCount > 0)   parts.add (juce::String (stillCount) + " still installed");
        if (pendingCount > 0) parts.add (juce::String (pendingCount) + " removal pending");
        if (unavailCount > 0) parts.add (juce::String (unavailCount) + " unavailable");
        report.summary = parts.isEmpty() ? juce::String ("No paths checked.")
                                         : ("Uninstall check: " + parts.joinIntoString (", ") + ".");
        return report;
    }

    juce::String formatRemovalConfirmationText (
        PluginRemovalAction action,
        const PluginRemovalEligibility& e,
        const juce::String& trashName)
    {
        juce::String text;
        text << "Plugin: " << e.name << "\n"
             << "Manufacturer: " << e.vendor << "\n"
             << "Version: " << e.version << "\n"
             << "Format: " << e.format << "\n"
             << "Status: " << e.statusLabel << "\n"
             << "Path: " << e.path << "\n";
        if (e.failureOrQuarantineReason.isNotEmpty())
            text << "Reason: " << e.failureOrQuarantineReason << "\n";

        text << "\n";
        if (e.songSlots.empty())
        {
            text << "Open song impact: Not referenced in the currently open song.\n";
        }
        else
        {
            text << "Open song impact (" << static_cast<int> (e.songSlots.size())
                 << (e.songSlots.size() == 1 ? " slot" : " slots") << "):\n";
            for (const auto& s : e.songSlots)
                text << "  - " << s.location << (s.activelyLoaded ? " (loaded)" : " (saved/blocked)") << "\n";
        }

        if (! e.siblingFormatPaths.isEmpty())
        {
            text << "\nLinked formats detected on disk (separate installations):\n";
            for (const auto& sib : e.siblingFormatPaths)
                text << "  - " << sib << "\n";
        }

        text << "\n";
        if (action == PluginRemovalAction::uninstall)
        {
            text << "Action: Open " << e.uninstallInfo.displayName << ".\n"
                 << e.uninstallInfo.launcherDescription << "\n";
            if (e.uninstallInfo.suiteWarning.isNotEmpty())
                text << "Suite warning: " << e.uninstallInfo.suiteWarning << "\n";
            text << "\nOther saved projects and other audio applications may also depend on this product. "
                    "Mr Music Studio will preserve your saved plugin settings, automation, routing and slot order.";
        }
        else if (action == PluginRemovalAction::moveToTrash)
        {
            text << "Action: Move ONLY this single " << e.format << " installation to the " << trashName << ".\n"
                 << "Parent folders, sibling plugin formats, presets, licenses and sample libraries will not be touched.\n\n"
                 << "Other saved projects and other audio applications may also need this plugin. "
                    "Your saved plugin settings, automation, routing and slot order will remain intact in Mr Music Studio. "
                    "To undo later, restore the file from the " << trashName << " and rescan (project Undo does not restore OS files).";
        }
        else
        {
            text << "Action: Remove this entry from Mr Music Studio's plugin catalog only.\n"
                 << "The installed files on disk will stay untouched, and your quarantine/safety records will be preserved. "
                 << "A later scan can rediscover this installation if it remains in a scanned folder.";
        }
        return text;
    }
}
