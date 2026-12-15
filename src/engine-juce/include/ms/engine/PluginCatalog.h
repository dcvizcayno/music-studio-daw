#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <optional>
#include <vector>

namespace ms::engine
{
    /** Outcome of validating a discovered plugin file (ADR-0149).
        Only `crash` and `timeout` qualify for automatic quarantine. */
    enum class ProbeOutcome
    {
        ok,
        crash,
        timeout,
        validationError,
        cancelled,
        scannerLaunchFailed,
        unsupportedFormat
    };

    [[nodiscard]] juce::String probeOutcomeToString (ProbeOutcome);
    [[nodiscard]] ProbeOutcome probeOutcomeFromString (const juce::String&);

    /** Compiled plugin format hosting capability on the current platform (ADR-0149). */
    struct PlatformFormatCapability
    {
        juce::String format;
        juce::String extensions;
        bool hosted = false;
        bool detectedOnly = false;
        juce::String note;
    };

    [[nodiscard]] std::vector<PlatformFormatCapability> platformFormatCapabilities();

    /** Availability of one scanned root directory. */
    struct ScanRootStatus
    {
        juce::File folder;
        bool exists = false;
        bool readable = false;
    };

    /** Result of walking configured plugin folders before probing. */
    struct ScanDiscoveryResult
    {
        std::vector<juce::File> files;
        std::vector<ScanRootStatus> roots;
        bool truncated = false;
    };

    /** One plugin file the scanner looked at (ADR-0050, ADR-0149). */
    struct PluginEntry
    {
        juce::String path;          ///< full path of the plugin file or bundle
        juce::String name;          ///< the plugin's own name; the file name until probed
        juce::String vendor;
        juce::String version;
        juce::String format;        ///< "VST3", "CLAP", "AudioUnit", "LV2", "AAX"
        juce::String stableId;      ///< stable plugin identifier (CLAP id / JUCE identifier)
        juce::String category;      ///< optional vendor/host category
        juce::String lastScannedUtc;
        bool isInstrument = false;
        bool hasEditor = false;
        juce::int64 fileSize = 0;   ///< bytes; a bundle counts its main folder entry
        juce::int64 modified = 0;   ///< milliseconds since 1970, of the file or bundle folder
        ProbeOutcome outcome = ProbeOutcome::ok;
        bool presentOnDisk = true;
        juce::String error;         ///< why it could not be loaded; empty when it loaded

        [[nodiscard]] bool usable() const { return outcome == ProbeOutcome::ok && error.isEmpty() && presentOnDisk; }
        [[nodiscard]] bool isUnsupportedFormat() const noexcept { return outcome == ProbeOutcome::unsupportedFormat; }
        [[nodiscard]] bool shouldAutoQuarantine() const noexcept
        {
            return outcome == ProbeOutcome::crash || outcome == ProbeOutcome::timeout;
        }
        [[nodiscard]] juce::String kindName() const { return isInstrument ? "instrument" : "effect"; }

        [[nodiscard]] juce::var toVar() const;
        [[nodiscard]] static std::optional<PluginEntry> fromVar (const juce::var&);
    };

    /** The plugin folders each system's plugins install into (VST3, CLAP, AU, LV2). */
    [[nodiscard]] juce::Array<juce::File> standardPluginFolders();

    /** Plugin files and bundles under `folders`, plus per-root availability and truncation status. */
    [[nodiscard]] ScanDiscoveryResult discoverPluginFiles (const juce::Array<juce::File>& folders, int maxFiles = 10000);

    /** Plugin files and bundles under `folders`, without bundle contents, the same file
        reached twice (links, nested folders) or more than `maxFiles`. Sorted by name. */
    [[nodiscard]] std::vector<juce::File> findPluginFiles (const juce::Array<juce::File>& folders, int maxFiles = 2000);

    /** The format a file's extension names: "VST3", "CLAP", "AudioUnit", "LV2", "AAX", or empty. */
    [[nodiscard]] juce::String pluginFormatOf (const juce::File&);

    /** True when `pluginFormatOf(file)` is detected for user clarity only and must never be probed (e.g. AAX). */
    [[nodiscard]] bool isDetectedOnlyPluginFormat (const juce::File&);

    /** Builds a detected-only entry (such as .aaxplugin) without executing or probing the binary. */
    [[nodiscard]] PluginEntry makeUnsupportedPluginEntry (const juce::File&);

    /** Loads the plugin in this process and describes it. Message thread. A plugin that
        crashes takes the process with it, so the app runs this in a child process. */
    [[nodiscard]] PluginEntry probePluginHere (const juce::File&);

    /** What --probe-plugin writes to its --probe-out file: a marker and the entry as one-line JSON. */
    [[nodiscard]] juce::String probeAnswer (const PluginEntry&);

    /** Runs `command` (the app with --probe-plugin <file>) plus "--probe-out <temp file>",
        waits up to `timeoutMs` and reads the entry it writes there. Classifies crashes, timeouts,
        cancellations, scanner launch errors, and validation errors distinctly (ADR-0149). */
    [[nodiscard]] PluginEntry probePluginInChild (const juce::StringArray& command, const juce::File& plugin, int timeoutMs = 30000);

    /** The scanned plugins, kept between runs in a JSON cache file. A file is probed again
        only when it is new or its size or date changed.
        Not thread-safe: the scanner hands results to the message thread. */
    class PluginCatalog
    {
    public:
        static constexpr int fileVersion = 1;

        [[nodiscard]] const std::vector<PluginEntry>& entries() const noexcept { return list; }
        [[nodiscard]] const PluginEntry* find (const juce::String& path) const;

        /** True when `file` has no entry, was previously missing, or its size or date changed. */
        [[nodiscard]] bool needsProbe (const juce::File& file) const;

        /** Adds or replaces the entry for its path. */
        void put (PluginEntry);
        /** Removes only the single catalog entry matching `path` (normalized). Returns true if removed. */
        bool removeEntry (const juce::String& path);
        /** Updates `presentOnDisk` for one catalog entry without altering other entries. Returns true if changed. */
        bool setPresentOnDisk (const juce::String& path, bool present);
        /** Keeps only entries whose path is in `present`. Returns how many went. */
        int keepOnly (const std::vector<juce::File>& present);
        /** Reconciles disk presence safely after a full or folder-only scan:
            - Marks every entry in `present` as `presentOnDisk = true`.
            - When `!truncated`, marks absent entries inside scanned roots as `presentOnDisk = false`
              instead of deleting them (offline drives and partial scans preserve metadata).
            - Never touches entries outside `scannedRoots` when `partialRootsOnly` is true. */
        int reconcilePresence (const ScanDiscoveryResult& discovery, bool partialRootsOnly = false);
        void clear() { list.clear(); }

        /** Entries whose name, vendor, format or kind contains every word of `text`
            (case ignored), optionally only instruments or only effects, usable first. */
        [[nodiscard]] std::vector<const PluginEntry*> search (const juce::String& text,
                                                              std::optional<bool> instruments = std::nullopt,
                                                              bool includeFailed = false) const;

        /** Finds one plugin by name (exact, then unique prefix, case ignored) or full path. */
        [[nodiscard]] const PluginEntry* resolve (const juce::String& nameOrPath, std::optional<bool> instruments = std::nullopt) const;

        [[nodiscard]] juce::Result load (const juce::File& cache);
        [[nodiscard]] juce::Result save (const juce::File& cache) const;

        /** Where the app keeps its cache: <app data>/Music Studio/plugin-cache.json. */
        [[nodiscard]] static juce::File defaultCacheFile();

        /** The size and date the catalog compares, for a file or bundle. */
        static void stampOf (const juce::File&, juce::int64& size, juce::int64& modified);

    private:
        std::vector<PluginEntry> list;
    };

    /** Scans the folders on its own thread: probes each new or changed file through `probe`
        (normally a child process), reporting progress and each finished entry to the
        message thread. Destroying it stops the scan. */
    class PluginScanner final : private juce::Thread
    {
    public:
        using Probe = std::function<PluginEntry (const juce::File&)>;
        struct Callbacks
        {
            std::function<void (int done, int total, const juce::String& current)> progress;
            std::function<void (PluginEntry)> found;
            std::function<void (std::vector<juce::File> present, bool cancelled)> finished;
            std::function<void (ScanDiscoveryResult discovery, bool cancelled)> finishedDetailed;
        };

        /** `known` is a copy of the catalog (to skip unchanged files); `all` probes everything. */
        PluginScanner (juce::Array<juce::File> folders, PluginCatalog known, bool all, Probe probe, Callbacks callbacks);
        ~PluginScanner() override;

        void start() { startThread(); }
        void cancel() { signalThreadShouldExit(); }
        [[nodiscard]] bool running() const { return isThreadRunning(); }

    private:
        void run() override;

        juce::Array<juce::File> folders;
        PluginCatalog known;
        bool all;
        Probe probe;
        std::shared_ptr<Callbacks> callbacks;
        std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    };
}
