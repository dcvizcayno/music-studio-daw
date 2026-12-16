#pragma once

#include "MvsPresetFormat.h"
#include "MvsProductInfo.h"

#include <ms/dsp/MrVocalStudio.h>
#include <ms/dsp/MrVocalStudioAnalysis.h>

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ms::mvs
{
    inline constexpr size_t maxSessionFileBytes = 2097152; // 2 MB

    struct SessionTake
    {
        std::string id;
        std::string name;
        std::string dryPath;           ///< Relative to session folder when collected
        std::string processedPath;     ///< Optional processed render copy
        double trimStartSec = 0.0;
        double trimEndSec   = 0.0;     ///< 0 = full length
        double fadeInSec    = 0.005;
        double fadeOutSec   = 0.005;
        float gainDb        = 0.0f;
        bool muted          = false;
    };

    struct BackingTrackSpec
    {
        std::string path;
        float gainDb   = -3.0f;
        bool muted     = false;
        bool keySource = true;
    };

    struct TimedLyricLine
    {
        double startSec = 0.0;
        double endSec   = 0.0;
        std::string text;
    };

    struct TimedMomentItem
    {
        int kind            = 0;       ///< ms::dsp::mrVocalStudio::MomentKind
        double startSec     = 0.0;
        double endSec       = 0.0;
        float wetMix        = 0.65f;
        float fadeMs        = 15.0f;
        float preRollSec    = 0.0f;
        float tailSec       = 1.2f;
        int stutterDivision = 2;
        bool bypassed       = false;
    };

    struct RecoveryMetadata
    {
        bool dirty = false;
        std::string autosaveTimestampUtc;
        std::string partialTakePath;
    };

    struct SessionDocument
    {
        int schemaVersion = sessionSchemaVersion;
        bool readOnlyNewerSchema = false;

        std::string sessionName = "Untitled Session";
        double bpm = 120.0;
        int keyTonic = 0;       ///< 0..11 (C..B)
        int keyScale = 1;       ///< 0 Chromatic, 1 Major, 2 Minor...
        double selectionStartSec = 0.0;
        double selectionEndSec   = 0.0;
        bool loopEnabled = false;
        int recordingOffsetSamples = 0;

        int activeTakeIndex = -1;
        std::vector<SessionTake> takes;
        BackingTrackSpec backingTrack;
        std::vector<TimedLyricLine> lyrics;
        std::vector<TimedMomentItem> moments;

        std::array<float, outerParamCount> outerParams {};
        ms::dsp::mrVocalStudio::RackState rackState = ms::dsp::mrVocalStudio::defaultRackState();
        AssignableMap assignableMap {};
        RecoveryMetadata recovery;
    };

    struct MissingMediaEntry
    {
        std::string ownerRole;     ///< "take:dry", "take:processed", "backing"
        int takeIndex = -1;
        std::string storedPath;
    };

    [[nodiscard]] SessionDocument makeDefaultSession();

    [[nodiscard]] std::string encodeSessionJson (const SessionDocument& doc);

    /** Decodes a .mvsession JSON document. If schemaVersion > sessionSchemaVersion,
        sets out.readOnlyNewerSchema = true while preserving readable fields. */
    bool decodeSessionJson (std::string_view jsonText, SessionDocument& out, std::string* errorOut = nullptr);

    bool saveSessionFile (const std::filesystem::path& path, const SessionDocument& doc, std::string* errorOut = nullptr);
    bool loadSessionFile (const std::filesystem::path& path, SessionDocument& out, std::string* errorOut = nullptr);

    /** Resolves a stored relative or absolute media path against sessionDir. */
    [[nodiscard]] std::filesystem::path resolveSessionMediaPath (const std::filesystem::path& sessionDir,
                                                                 std::string_view storedPath);

    /** Returns every referenced media file that does not exist on disk. */
    [[nodiscard]] std::vector<MissingMediaEntry> findMissingSessionMedia (const SessionDocument& doc,
                                                                          const std::filesystem::path& sessionDir);

    /** Copies all existing external media files into `<sessionDir>/media/` and rewrites
        their paths in `doc` to portable relative paths. */
    bool collectSessionMedia (SessionDocument& doc,
                              const std::filesystem::path& sessionDir,
                              std::string* errorOut = nullptr);
}
