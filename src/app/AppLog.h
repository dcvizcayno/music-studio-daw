#pragma once

#include <juce_core/juce_core.h>

namespace ms::app
{
    /** The build identity (a commit, or "local"), generated at configure time (ADR-0052). */
    [[nodiscard]] const char* buildId();

    /** Session log and crash notes (ADR-0029).

        Each start moves "Music Studio.log" to "Music Studio.prev.log" and opens a new one, so
        the last two sessions are always on disk. A crash writes "Music Studio-crash.txt" (time,
        version, OS, stack) and, on Windows, a minidump "Music Studio-crash.dmp". Logs hold no
        song content, file contents or keys: only app events and file names. */
    namespace applog
    {
        /** The folder: next to the app when that folder is writable and holds a file named
            "portable" (a portable copy), otherwise the per-user app-data folder. */
        [[nodiscard]] juce::File folder();
        [[nodiscard]] juce::File currentLog();
        [[nodiscard]] juce::File previousLog();
        [[nodiscard]] juce::File crashSummary();

        /** How this copy was installed, for About and the log: "portable" (a portable copy),
            "AppImage", "installed" (the Windows setup) or empty (a bundle, a build folder). */
        [[nodiscard]] juce::String packageKind();
        /** "0.0.1 (build 1a2b3c4, portable)": version, build identity and package kind. */
        [[nodiscard]] juce::String describeBuild (const juce::String& appVersion, const juce::String& buildId);

        /** Rotates the logs, installs the logger and the crash handler. Safe to call once. */
        void start (const juce::String& appVersion);
        /** Writes a closing line and removes the logger. */
        void stop();
        /** One timestamped line (message thread or any thread). */
        void write (const juce::String& line);
    }
}
