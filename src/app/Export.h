#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

#include <functional>
#include <string>
#include <vector>

namespace ms::app
{
    enum class ExportFormat { wav, flac, ogg, mp3 };
    enum class Normalize { off, peak, loudness };

    struct ExportOptions
    {
        ExportFormat format = ExportFormat::wav;
        int bitDepth = 24;             ///< WAV 16, 24 or 32 (float); FLAC 16 or 24. Ignored by OGG and MP3.
        double sampleRate = 48000.0;
        int oggQualityIndex = 8;       ///< JUCE's Vorbis options, 0 (64 kbps) .. 10 (500 kbps); 8 = 256 kbps
        int mp3Kbps = 320;             ///< constant bit rate, 128 .. 320
        double fromBeat = 0.0, toBeat = -1.0;   ///< range; toBeat < 0 = the end of the song's content
        double tailSeconds = 2.0;      ///< after the range, so reverbs and releases ring out
        bool dither = true;            ///< TPDF dither when writing 16 or 24-bit integers
        Normalize normalize = Normalize::off;
        float targetLufs = -14.0f;     ///< Normalize::loudness
        float ceilingDbtp = -1.0f;     ///< peak normalizing, and the upper limit for loudness normalizing
        bool stems = false;            ///< also one file per track ("<name> - <track>.<ext>")
        juce::File lameExecutable;     ///< MP3 only: the LAME encoder (see findLame())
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
        juce::int64 clippedSamples = 0;   ///< samples at or over full scale (either channel)
        float gainDb = 0.0f;              ///< normalizing gain applied
        bool heldByCeiling = false;       ///< loudness normalizing stopped short to keep the peak ceiling
    };

    struct ExportResult
    {
        core::Result result = core::Result::success();
        std::vector<juce::File> files;   ///< the mix first, then stems
        LoudnessReport report;
    };

    /** Renders the song offline (in a private player, so playback is untouched) and writes it.
        Two passes when normalizing: one to measure, one to write. `progress` (0..1) is called
        between blocks; returning false cancels. Writes go to a temporary file first, so a
        failed or cancelled export never leaves half a file behind. */
    [[nodiscard]] ExportResult exportSong (const model::Project&, const juce::File& target, const ExportOptions&,
                                           const std::function<bool (float)>& progress = {});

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
}
