#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

/** Templates and zipped projects (FL plan step 7, ADR-0075). */
namespace ms::app
{
    inline constexpr const char* zippedProjectExtension = ".zip";
    /** The folder inside a zipped project that holds the song's media. */
    inline constexpr const char* zippedMediaFolder = "Samples";

    /** The built-in "Basic" template: drum channels (kick, clap, hat, snare), a bass and a keys
        synth on their own mixer channels, one empty pattern, and Drums, Bass, Keys and Audio
        tracks with nothing on them yet. 120 BPM, 4/4. */
    [[nodiscard]] model::Project basicTemplate();

    /** What saveZippedProject wrote. */
    struct ZipReport
    {
        int mediaFiles = 0;                 ///< files copied into the zip
        std::vector<std::string> missing;   ///< paths the song names that could not be read (left as they were)
    };

    /** Saves the song and every media file it uses (model::files) in one zip: the song at the
        top as "<name>.mssong" with its media paths made relative ("Samples/kick.wav"), the media
        under Samples/. Two files with the same name get "_2", "_3". Writes a temporary file
        first, so a failed save never leaves half a zip. Plugins are not included. */
    [[nodiscard]] core::Result saveZippedProject (const model::Project&, const juce::var& extras, const juce::File& zip,
                                                  ZipReport* report = nullptr);

    /** Unpacks a zipped project into `folder` (made when missing, must be empty if it exists),
        turns its relative media paths into full paths inside that folder, saves the song there
        and returns it in `song`. Refuses entries that would land outside the folder. */
    /** What unzipProject() refuses before writing anything (audit M10: zip bombs). */
    struct UnzipLimits
    {
        int maxEntries = 50000;
        juce::int64 maxBytes = 32LL * 1024 * 1024 * 1024;     ///< total unpacked size
        juce::int64 headroomBytes = 256LL * 1024 * 1024;      ///< free space left on the disk afterwards
    };

    [[nodiscard]] core::Result unzipProject (const juce::File& zip, const juce::File& folder, juce::File& song,
                                             const UnzipLimits& limits = {});

    /** A new, empty folder for unpacking `zip` next to it ("Song", then "Song (2)"...). */
    [[nodiscard]] juce::File unzipFolderFor (const juce::File& zip);

    /** The song templates in `folder` (*.mssong), sorted by name. */
    [[nodiscard]] juce::Array<juce::File> listTemplates (const juce::File& folder);
}
