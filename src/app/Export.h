#pragma once

#include <ms/core/Result.h>
#include <ms/engine/PluginPolicy.h>
#include <ms/model/Project.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ms::app
{
    enum class ExportFormat { wav, flac, ogg, mp3, aiff };
    enum class Normalize { off, peak, loudness };
    /** Extra files next to the mix (ADR-0045). Tracks: each track with clips played alone.
        Buses: each channel that feeds the master directly (a bus or a track's own channel)
        with everything that flows into it, so the set adds up to the mix. */
    enum class StemMode { none, tracks, buses };
    /** What happens to the sound after the range (FL's "tail", ADR-0075). Leave: it rings out
        for tailSeconds after the range. Cut: the file stops at the range's end. Wrap: the
        ring-out is mixed back onto the start, so the file is exactly the range long and loops
        without a gap or a click (drum loops, game music). */
    enum class TailMode { leave, wrap, cut };

    /** Outcome of reading back and verifying embedded Song Info in one exported audio file (FIX-02 / ADR-0170). */
    enum class MetadataVerificationStatus
    {
        verified,
        verifiedWithCommentFallback,
        incomplete,
        unverified,
        noSongInfo
    };

    /** One expected Song Info field checked against the actual bytes read from an exported file. */
    struct MetadataFieldCheck
    {
        std::string fieldName;
        std::string expectedValue;
        std::string actualValue;
        std::string targetTag;
        bool matched = false;
        bool viaCommentFallback = false;
        bool critical = false;
    };

    /** Per-file Song Info verification report read directly from the finished audio container. */
    struct FileMetadataReport
    {
        juce::File file;
        ExportFormat format = ExportFormat::wav;
        std::string outputLabel;
        MetadataVerificationStatus status = MetadataVerificationStatus::noSongInfo;
        std::vector<MetadataFieldCheck> fields;
        std::vector<std::string> dedicatedTagsRead;
        std::vector<std::string> creditsInComments;
        std::vector<std::string> missingOrMismatched;
        std::string readError;
        bool criticalMismatch = false;

        [[nodiscard]] std::string summaryText() const;
        [[nodiscard]] std::string detailedText() const;
    };

    /** Optional deterministic fault injection for automated metadata failure-handling tests (always `none` in production). */
    enum class MetadataTestFault
    {
        none,
        dropAllTags,
        corruptTitle,
        corruptUnreadable,
        dropFirstStemTags
    };

    struct ExportOptions
    {
        ExportFormat format = ExportFormat::wav;
        int bitDepth = 24;             ///< WAV 16, 24 or 32 (float); FLAC 16 or 24. Ignored by OGG and MP3.
        double sampleRate = 48000.0;
        int oggQualityIndex = 8;       ///< JUCE's Vorbis options, 0 (64 kbps) .. 10 (500 kbps); 8 = 256 kbps
        int mp3Kbps = 320;             ///< constant bit rate, 128 .. 320
        double fromBeat = 0.0, toBeat = -1.0;   ///< range; toBeat < 0 = the end of the song's content
        double tailSeconds = 2.0;      ///< after the range, so reverbs and releases ring out
        TailMode tail = TailMode::leave;
        bool dither = true;            ///< TPDF dither when writing 16 or 24-bit integers
        Normalize normalize = Normalize::off;
        float targetLufs = -14.0f;     ///< Normalize::loudness
        float ceilingDbtp = -1.0f;     ///< peak normalizing, and the upper limit for loudness normalizing
        StemMode stems = StemMode::none;
        /** Stem file names. Tokens: {project} (the mix's file name), {n} (01, 02...), {name},
            {kind} (track or bus), {bpm}, {date} (YYYY-MM-DD). */
        std::string stemNames = "{project} - {name}";
        bool masterEffects = true;           ///< the mix plays through the master channel's effects
        bool masterEffectsOnStems = false;   ///< stems too (off: stems stay clean for mastering)
        juce::File lameExecutable;     ///< MP3 only: the LAME encoder (see findLame())
        engine::PluginLoadPolicy pluginPolicy;  ///< disabled / quarantined / Safe Recovery enforcement (ADR-0149)
        /** When false (default), a critical metadata mismatch or unreadable verification fails
            BEFORE replacing any existing target file. Set true only when explicitly saving a
            separate unverified copy. */
        bool allowUnverifiedWrite = false;
        MetadataTestFault testFault = MetadataTestFault::none;
    };

    /** What the mix measured, after any normalizing gain (EBU R 128 / ITU-R BS.1770). */
    struct LoudnessReport
    {
        double seconds = 0.0;
        float integratedLufs = -70.0f;
        float maxShortTermLufs = -70.0f;
        float maxMomentaryLufs = -70.0f;
        float truePeakDbtp = -120.0f;
        float samplePeakDbfs = -120.0f;
        float loudnessRange = 0.0f;       ///< LRA in LU (EBU Tech 3342)
        juce::int64 clippedSamples = 0;   ///< samples at or over full scale (either channel)
        float gainDb = 0.0f;              ///< normalizing gain applied
        bool heldByCeiling = false;       ///< loudness normalizing stopped short to keep the peak ceiling
        bool masterLimiter = false;       ///< the mix went through a limiter on the master
    };

    struct ExportResult
    {
        core::Result result = core::Result::success();
        std::vector<juce::File> files;                    ///< the mix first, then stems
        std::vector<FileMetadataReport> metadataReports;  ///< per-file verified metadata read back from disk
        std::vector<std::string> warnings;                ///< pre-render warnings (e.g. inactive retired built-in slots)
        bool metadataVerificationFailed = false;
        LoudnessReport report;

        [[nodiscard]] MetadataVerificationStatus overallMetadataStatus() const noexcept;
    };

    /** Returns pre-render warning lines for any inactive retired built-in effect slots (e.g. legacy
        Mr. Vocal Studio) in `project`. Empty when the project has no retired built-in slots. */
    [[nodiscard]] std::vector<std::string> retiredEffectWarnings (const model::Project& project);

    /** Renders the song offline (in a private player, so playback is untouched) and writes it.
        Two passes when normalizing: one to measure, one to write. `progress` (0..1) is called
        between blocks; returning false cancels. Writes go to a temporary file first and verify
        embedded Song Info before replacing the destination, so a failed or cancelled export
        never corrupts an existing master. */
    [[nodiscard]] ExportResult exportSong (const model::Project&, const juce::File& target, const ExportOptions&,
                                           const std::function<bool (float)>& progress = {});

    /** Plays [fromBeat, toBeat) of the song plus `tailSeconds` through a private player and
        hands each stereo block to `sink` (return false to stop). Loop is off. Used by export
        and the co-producer's analysis. Returns false if `sink` stopped it. */
    bool renderSong (const model::Project&, double fromBeat, double toBeat, double tailSeconds, double sampleRate,
                     const std::function<bool (juce::AudioBuffer<float>&, int numSamples)>& sink,
                     const engine::PluginLoadPolicy& pluginPolicy = {});

    /** A delivery target for the Release Check. */
    struct ReleaseTarget
    {
        const char* name = "";
        float lufs = -14.0f;
        float maxTruePeak = -1.0f;
    };

    /** Targets offered in the export dialog. Streaming services normalize playback loudness, so
        these are reference levels, not rules: a quieter master is turned up only on some services. */
    [[nodiscard]] const std::vector<ReleaseTarget>& releaseTargets();

    /** Plain-language findings for a report against a target, most important first. Empty
        findings never happen: a clean report says so. */
    [[nodiscard]] std::vector<std::string> releaseCheck (const LoudnessReport&, const ReleaseTarget&);

    /** The LAME encoder if one is installed (PATH, then the usual install folders), else an
        invalid File. MP3 export runs it as a separate program. */
    [[nodiscard]] juce::File findLame();

    [[nodiscard]] const char* extensionFor (ExportFormat) noexcept;

    /** Every exported song's file name ends with when it was exported (ADR-0211): " - MMDDYYYYHHMM",
        local time on a 24-hour clock, so " - 122320260903" is 12/23/2026 09:03. */
    [[nodiscard]] juce::String exportStamp (juce::Time);
    /** The stamp a name (without extension) ends with, or an empty string. */
    [[nodiscard]] juce::String exportStampOf (const juce::String& name);
    /** The name without the stamp it ends with, if any. */
    [[nodiscard]] juce::String withoutExportStamp (const juce::String& name);
    /** `name` + stamp + `extension` in `folder`, numbered before the stamp if that file exists. */
    [[nodiscard]] juce::File stampedExportFile (const juce::File& folder, const juce::String& name, const juce::String& extension, juce::Time);
    /** The file to write after the save dialog: a name that still ends with a stamp is used as
        chosen, anything else gets one. */
    [[nodiscard]] juce::File stampedExportChoice (const juce::File& chosen, const juce::String& extension, juce::Time);

    /** A stem's file name (without extension) from a template; never empty, never a path. */
    [[nodiscard]] juce::String stemFileName (const std::string& pattern, const juce::String& project, int number,
                                             const std::string& name, const char* kind, double bpm);

    /** A song's tags for exported files (ADR-0058, FIX-02), as Vorbis comment names and values in a
        fixed order: TITLE, ARTIST, DATE, KEY, RELEASETYPE, COMPOSER, LYRICIST, PRODUCER,
        MIXER, ENGINEER, PERFORMER ("Name (role)", one per performer), COMMENT (the credits),
        ENCODER. Empty and "None" credit placeholders are left out, while real song titles such as
        "None" are preserved. */
    using AudioTags = std::vector<std::pair<std::string, std::string>>;
    [[nodiscard]] AudioTags songTags (const model::SongInfo&);

    /** The song-level values an export writes besides SongInfo (ADR-0202): one immutable value
        built once per export and used for the mix, versions and every stem. */
    struct ExportTagContext
    {
        std::optional<double> startBpm;   ///< tempo at beat 0; written as a whole number (rounded half away from zero)
        std::string lyrics;               ///< canonical lyrics sheet text (increment 3); empty = none
        [[nodiscard]] bool operator== (const ExportTagContext&) const = default;
    };
    [[nodiscard]] ExportTagContext exportTagContext (const model::Project&);

    /** songTags plus ALBUM (model::albumTag), ALBUMARTIST (Stage name), BPM and LYRICS, added
        just before ENCODER. Blank optional values are left out. A song without any SongInfo
        stays untagged, as before (its BPM is not written either). */
    [[nodiscard]] AudioTags songTags (const model::SongInfo&, const ExportTagContext&);

    /** The integer BPM text written to TBPM / BPM ("90" for 90.4, "91" for 90.5). */
    [[nodiscard]] std::string bpmTagText (double bpm);

    /** Builds an ID3v2.3 tag (UTF-16 text frames with BOM, USLT for LYRICS) from `tags`. Only
        the frames this app writes into a WAV are included: TIT2, TPE1, TPE2, TALB, TBPM. */
    [[nodiscard]] juce::MemoryBlock buildWavId3Tag (const AudioTags&);

    /** Writes an embedded "id3 " chunk at the end of a RIFF WAV (replacing any existing one),
        keeping every other chunk, the audio bytes, padding and RIFF sizes valid. RF64 and files
        that would exceed 4 GB are left untouched and reported as skipped (`skipped` = true). */
    [[nodiscard]] core::Result writeWavId3Chunk (const juce::File&, const AudioTags&, bool* skipped = nullptr);
    /** Replaces (or appends) the ID3v2.3 IFF chunk ("ID3 ") in an AIFF file. */
    [[nodiscard]] core::Result writeAiffId3Chunk (const juce::File&, const AudioTags&);

    /** Replaces the Vorbis comment header of an Ogg Vorbis file with `tags` (Vorbis names, as
        for FLAC), re-paging the comment and setup headers, renumbering later pages and
        recomputing every changed page checksum. Audio packets are copied unchanged. */
    [[nodiscard]] core::Result writeOggComments (const juce::File&, const AudioTags&);

    /** Adds frames to the ID3v2.3/2.4 tag at the start of an MP3 (USLT lyrics, or any frames
        LAME's command line cannot write), rewriting the file through a temporary copy. */
    [[nodiscard]] core::Result appendMp3Id3Frames (const juce::File&, const AudioTags&);

    /** Result of independently parsing container metadata bytes (WAV RIFF LIST/INFO, FLAC VORBIS_COMMENT,
        Ogg Vorbis comment header, MP3 ID3v2.3/v2.4) without requiring FFmpeg. */
    struct ReadFileTagsResult
    {
        bool ok = false;
        std::optional<ExportFormat> detectedFormat;
        AudioTags tags;
        std::string error;
    };

    /** Detects container by content magic bytes (works on extensionless temp files) and reads
        embedded metadata directly from the container structure. */
    [[nodiscard]] ReadFileTagsResult readExportedFileTags (const juce::File& file,
                                                           std::optional<ExportFormat> expectedFormat = {});

    /** Verifies every populated expected Song Info field against the actual tags read back from `file`. */
    [[nodiscard]] FileMetadataReport verifyExportedFileMetadata (const juce::File& file,
                                                                 ExportFormat format,
                                                                 const model::SongInfo& expectedInfo,
                                                                 const std::string& outputLabel = "Mix",
                                                                 const ExportTagContext& context = {});

    /** Writes `tags` into a FLAC file as its VORBIS_COMMENT block, replacing any there,
        rewriting the file through a temporary copy. */
    [[nodiscard]] core::Result writeFlacTags (const juce::File&, const AudioTags&);
    /** The VORBIS_COMMENT tags of a FLAC file (empty when it has none or is not FLAC). */
    [[nodiscard]] AudioTags readFlacTags (const juce::File&);

    /** LAME command line options that write `tags` as an ID3v2.3 tag in UTF-16 without mutating quotes or backslashes. */
    [[nodiscard]] juce::StringArray lameTagArguments (const AudioTags&);

    /** Exact Windows CommandLineToArgvW-compatible quoting (preserves double quotes and trailing backslashes). */
    [[nodiscard]] juce::String formatWindowsCommandLine (const juce::StringArray& args);

    /** The channels "Each bus" stems render: every channel that reaches the master directly and
        has something flowing into it, in channel order. */
    [[nodiscard]] std::vector<int> busStemChannels (const model::Project&);
}
