#include "AppLog.h"

#include <atomic>
#include <memory>

#if JUCE_WINDOWS
 #include <windows.h>
 #include <dbghelp.h>
 #pragma comment (lib, "dbghelp.lib")
#endif

namespace ms::app::applog
{
    namespace
    {
        std::unique_ptr<juce::FileLogger> logger;
        juce::String version;
        std::atomic<bool> started { false };

        // Written before a crash so the handler needs no allocation to find them.
        char crashTextPath[2048] {};
       #if JUCE_WINDOWS
        wchar_t crashDumpPath[2048] {};
       #endif

        void onCrash (void* info)
        {
            // Best effort: the process is going down, so keep this short.
            juce::String text;
            text << "Music Studio " << version << " crashed at " << juce::Time::getCurrentTime().toISO8601 (true) << "\n"
                 << juce::SystemStats::getOperatingSystemName() << ", " << juce::SystemStats::getCpuModel() << "\n\n"
                 << juce::SystemStats::getStackBacktrace();
            juce::File (juce::String (crashTextPath)).replaceWithText (text);

           #if JUCE_WINDOWS
            if (auto file = CreateFileW (crashDumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                file != INVALID_HANDLE_VALUE)
            {
                MINIDUMP_EXCEPTION_INFORMATION exception {};
                exception.ThreadId = GetCurrentThreadId();
                exception.ExceptionPointers = static_cast<EXCEPTION_POINTERS*> (info);
                exception.ClientPointers = FALSE;
                MiniDumpWriteDump (GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpNormal,
                                   info != nullptr ? &exception : nullptr, nullptr, nullptr);
                CloseHandle (file);
            }
           #else
            (void) info;
           #endif

            if (logger != nullptr)
                logger->logMessage ("Crashed. See " + juce::File (juce::String (crashTextPath)).getFileName());
        }

        bool isPortable (const juce::File& appFolder)
        {
            return appFolder.getChildFile ("portable").existsAsFile() && appFolder.hasWriteAccess();
        }
    }

    juce::File folder()
    {
        const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        if (const auto appFolder = exe.getParentDirectory(); isPortable (appFolder))
            return appFolder.getChildFile ("Logs");
       #if JUCE_MAC
        return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Logs/Music Studio");
       #else
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Music Studio").getChildFile ("Logs");
       #endif
    }

    juce::String packageKind()
    {
        const auto appFolder = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        if (isPortable (appFolder))
            return "portable";
        if (juce::SystemStats::getEnvironmentVariable ("APPIMAGE", {}).isNotEmpty())
            return "AppImage";
       #if JUCE_WINDOWS
        if (appFolder.getChildFile ("unins000.exe").existsAsFile())
            return "installed";
       #elif JUCE_MAC
        if (appFolder.getFileName() == "MacOS"
            && appFolder.getParentDirectory().getFileName() == "Contents"
            && appFolder.getParentDirectory().getParentDirectory().hasFileExtension (".app"))
            return "bundle";
       #endif
        return {};
    }

    BuildInfo currentBuildInfo()
    {
        return buildinfo::current (packageKind());
    }

    juce::String describeBuild (const juce::String& appVersion, const juce::String& buildIdOverride)
    {
        auto info = currentBuildInfo();
        if (appVersion.trim().isNotEmpty())
            info.productVersion = appVersion.trim();
        if (buildIdOverride.trim().isNotEmpty())
            info.revision = buildIdOverride.trim();
        return buildinfo::describeBuild (info);
    }

    juce::File currentLog()   { return folder().getChildFile ("Music Studio.log"); }
    juce::File previousLog()  { return folder().getChildFile ("Music Studio.prev.log"); }
    juce::File crashSummary() { return folder().getChildFile ("Music Studio-crash.txt"); }

    void start (const juce::String& appVersion)
    {
        if (started.exchange (true))
            return;
        version = appVersion;
        const auto dir = folder();
        dir.createDirectory();

        const auto current = currentLog();
        if (current.existsAsFile())
        {
            previousLog().deleteFile();
            current.moveFileTo (previousLog());
        }

        crashSummary().getFullPathName().copyToUTF8 (crashTextPath, sizeof (crashTextPath));
       #if JUCE_WINDOWS
        dir.getChildFile ("Music Studio-crash.dmp").getFullPathName().copyToUTF16 (reinterpret_cast<juce::CharPointer_UTF16::CharType*> (crashDumpPath),
                                                                                    sizeof (crashDumpPath));
       #endif

        const juce::String welcome = "Music Studio " + appVersion + " on " + juce::SystemStats::getOperatingSystemName()
                                   + ", session started " + juce::Time::getCurrentTime().toISO8601 (true);
        logger = std::make_unique<juce::FileLogger> (current, welcome, 0);
        juce::Logger::setCurrentLogger (logger.get());
        juce::SystemStats::setApplicationCrashHandler (onCrash);
    }

    void stop()
    {
        if (logger == nullptr)
            return;
        logger->logMessage ("Session ended normally " + juce::Time::getCurrentTime().toISO8601 (true));
        juce::Logger::setCurrentLogger (nullptr);
        logger.reset();
        started.store (false);
    }

    void write (const juce::String& line)
    {
        if (logger != nullptr)
            logger->logMessage (juce::Time::getCurrentTime().formatted ("%H:%M:%S  ") + line);
    }
}
