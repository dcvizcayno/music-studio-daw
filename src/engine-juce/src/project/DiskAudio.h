#pragma once

#include "ms/engine/ProjectPlayer.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <cstdint>
#include <memory>
#include <string>

namespace ms::engine::disk
{
    /** Disk streaming for long audio files (audit M1, ADR-0120).

        A long file is decoded once, in pieces, into one raw 32-bit float file per channel in a cache
        folder, and those files are memory-mapped. The asset's buffer points straight at the mapped
        pages, so everything that reads an AudioAsset works unchanged, while the operating system
        keeps only the pages in use in memory and can drop them again under pressure. A read-ahead
        thread (see ProjectPlayer) touches the pages a little before they are played, so the audio
        thread does not wait on the disk. The cache files are deleted when the asset is released. */

    /** The folder the decoded files go in. Files left by a crash are removed the first time this
        is called in a run, when they are more than a day old. */
    [[nodiscard]] juce::File cacheFolder();

    /** Decodes `frames` frames of up to two channels from `reader` into mapped cache files and
        returns the asset, or nullptr (with `error`) when the disk is full or mapping fails, so the
        caller can fall back to memory. Peaks are worked out on the way. */
    [[nodiscard]] std::shared_ptr<AudioAsset> decodeToDisk (juce::AudioFormatReader& reader, int frames, int channels,
                                                            const juce::File& folder, std::string& error);

    /** Reads one value from every memory page of [startFrame, startFrame + count) of each channel,
        so the operating system has them in memory before the audio thread needs them. */
    void touch (const AudioAsset& asset, std::int64_t startFrame, std::int64_t count) noexcept;
}
