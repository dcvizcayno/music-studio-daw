#pragma once

#include <ms/core/Result.h>
#include <ms/engine/PluginPolicy.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

/** F10 · DAWproject Exchange (ADR-0160): editable .dawproject v1.0 ZIP/XML export and import.
    Maps tracks, audio clip positions/offsets/fades/media, MIDI clips/notes, tempo changes,
    channel levels and supported pan settings. Generates an explicit compatibility report,
    preserves original projects and media, supports optional rendered audio fallbacks for
    unsupported devices, validates archive paths and size limits, and never executes embedded code. */
namespace ms::app::dawproject
{
    inline constexpr const char* fileExtension = ".dawproject";

    struct Limits
    {
        int maxEntries = 1000;
        std::int64_t maxUncompressedBytes = 2LL * 1024 * 1024 * 1024;   ///< 2 GiB safety cap
        std::int64_t maxXmlBytes = 32LL * 1024 * 1024;                  ///< 32 MiB XML cap
        std::int64_t headroomBytes = 64LL * 1024 * 1024;                ///< 64 MiB free disk headroom
    };

    /** The most audio one archive holds: ZIP sizes are 32-bit here, less room for the XML and headers. */
    inline constexpr std::int64_t maxArchiveBytes = 4LL * 1024 * 1024 * 1024 - 64LL * 1024 * 1024;

    struct ExportOptions
    {
        bool renderUnsupportedFallbacks = false;   ///< render 24-bit WAV reference stems for tracks with unsupported inserts/devices
        double fallbackSampleRate = 48000.0;
        std::atomic<bool>* cancel = nullptr;
        engine::PluginLoadPolicy pluginPolicy;     ///< which plugins the fallback stems may load, as for song exports
        /** Called on the exporting thread while it works: 0..1, never going back, and what it is
            doing in plain words ("Rendering Lead Vocal (2 of 9)"). */
        std::function<void (float, const juce::String&)> progress;
    };

    struct ImportOptions
    {
        Limits limits {};
        std::atomic<bool>* cancel = nullptr;
    };

    struct CompatibilityReport
    {
        bool isImport = false;
        int tracksMapped = 0;
        int audioClipsMapped = 0;
        int midiClipsMapped = 0;
        int midiNotesMapped = 0;
        int tempoChangesMapped = 0;
        int fallbackStemsRendered = 0;
        std::vector<std::string> mappedSummary;
        std::vector<std::string> unsupportedFields;
        std::vector<std::string> missingMedia;
        std::vector<std::string> warnings;
        bool cancelled = false;

        [[nodiscard]] bool hasUnsupportedOrWarnings() const noexcept
        {
            return ! unsupportedFields.empty() || ! missingMedia.empty() || ! warnings.empty();
        }

        /** Human-readable multi-line report for dialogs, logs and QA evidence (pure ASCII). */
        [[nodiscard]] juce::String toText() const;
    };

    /** Returns true if `song` contains inserts or devices that cannot transfer natively via DAWproject XML. */
    [[nodiscard]] bool hasUnsupportedDevices (const model::Project& song) noexcept;

    /** Exports `song` to a standards-compliant .dawproject ZIP/XML archive without mutating `song`
        or any original audio file. It can take minutes for a long song, so the app runs it on a
        background thread with its own copy of the song (ADR-0228). Writes atomically via a temporary file; cancellation leaves no
        partial archive behind. */
    [[nodiscard]] core::Result exportDawProject (const model::Project& song,
                                                 const juce::File& destinationFile,
                                                 CompatibilityReport& report,
                                                 const ExportOptions& options = {});

    /** Validates and imports a .dawproject archive into `outProject` without mutating any active
        session. Extracts safe audio media into `mediaExtractFolder`. Rejects path traversal,
        oversized/malformed archives, and ignores/flags any non-audio/executable entries without
        ever executing embedded content. */
    [[nodiscard]] core::Result importDawProject (const juce::File& archiveFile,
                                                 const juce::File& mediaExtractFolder,
                                                 model::Project& outProject,
                                                 CompatibilityReport& report,
                                                 const ImportOptions& options = {});
}
