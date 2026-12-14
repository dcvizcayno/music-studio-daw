#include "DiskAudio.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ms::engine::disk
{
    namespace
    {
        /** The mapped channel files of one asset. Unmaps, then deletes the files, when the last
            holder (the asset) lets go. */
        struct MappedChannels
        {
            std::vector<juce::File> files;
            std::vector<std::unique_ptr<juce::MemoryMappedFile>> maps;

            ~MappedChannels()
            {
                maps.clear();   // unmap first: Windows will not delete a mapped file
                for (const auto& f : files)
                    f.deleteFile();
            }
        };

        constexpr int decodeChunk = 1 << 16;
    }

    juce::File cacheFolder()
    {
        static const juce::File folder = [] {
            auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Music Studio audio cache");
            f.createDirectory();
            const auto dayAgo = juce::Time::getCurrentTime() - juce::RelativeTime::days (1.0);
            for (const auto& old : f.findChildFiles (juce::File::findFiles, false, "*.f32"))
                if (old.getLastModificationTime() < dayAgo)
                    old.deleteFile();   // fails harmlessly if another running copy still maps it
            return f;
        }();
        return folder;
    }

    std::shared_ptr<AudioAsset> decodeToDisk (juce::AudioFormatReader& reader, int frames, int channels,
                                              const juce::File& folder, std::string& error)
    {
        if (frames <= 0 || channels < 1 || channels > 2)
        {
            error = "nothing to decode";
            return nullptr;
        }
        if (! folder.isDirectory() && ! folder.createDirectory())
        {
            error = "cannot make the audio cache folder " + folder.getFullPathName().toStdString();
            return nullptr;
        }

        auto backing = std::make_shared<MappedChannels>();
        std::vector<std::unique_ptr<juce::FileOutputStream>> outs;
        const auto stem = juce::Uuid().toDashedString();
        for (int ch = 0; ch < channels; ++ch)
        {
            auto file = folder.getNonexistentChildFile (stem + "-" + juce::String (ch), ".f32", false);
            backing->files.push_back (file);
            auto out = std::make_unique<juce::FileOutputStream> (file);
            if (out->failedToOpen())
            {
                error = "cannot write " + file.getFullPathName().toStdString();
                return nullptr;   // ~MappedChannels removes what was made
            }
            outs.push_back (std::move (out));
        }

        auto asset = std::make_shared<AudioAsset>();
        asset->sampleRate = reader.sampleRate;
        const auto numPeaks = (frames + AudioAsset::framesPerPeak - 1) / AudioAsset::framesPerPeak;
        const bool stereo = channels > 1;
        asset->channelPeaks[0].resize (static_cast<size_t> (numPeaks));
        if (stereo)
            asset->channelPeaks[1].resize (static_cast<size_t> (numPeaks));

        // framesPerPeak divides decodeChunk, so a peak never straddles two chunks.
        static_assert (decodeChunk % AudioAsset::framesPerPeak == 0);
        juce::AudioBuffer<float> chunk (channels, decodeChunk);
        for (int start = 0; start < frames; start += decodeChunk)
        {
            const auto n = std::min (decodeChunk, frames - start);
            if (! reader.read (&chunk, 0, n, start, true, channels > 1))
                chunk.clear (0, n);
            for (int ch = 0; ch < channels; ++ch)
                if (! outs[static_cast<size_t> (ch)]->write (chunk.getReadPointer (ch), static_cast<size_t> (n) * sizeof (float)))
                {
                    error = "the disk is full (audio cache)";
                    return nullptr;
                }
            const float* ch0 = chunk.getReadPointer (0);
            const float* ch1 = stereo ? chunk.getReadPointer (1) : nullptr;
            for (int i = 0; i < n; i += AudioAsset::framesPerPeak)
            {
                float lo0 = 0.0f, hi0 = 0.0f, lo1 = 0.0f, hi1 = 0.0f;
                double sumSq0 = 0.0, sumSq1 = 0.0;
                const auto end = std::min (n, i + AudioAsset::framesPerPeak);
                const auto count = std::max (1, end - i);
                for (int k = i; k < end; ++k)
                {
                    const float s0 = ch0[k];
                    lo0 = std::min (lo0, s0);
                    hi0 = std::max (hi0, s0);
                    sumSq0 += static_cast<double> (s0) * s0;
                    if (stereo)
                    {
                        const float s1 = ch1[k];
                        lo1 = std::min (lo1, s1);
                        hi1 = std::max (hi1, s1);
                        sumSq1 += static_cast<double> (s1) * s1;
                    }
                }
                const auto idx = static_cast<size_t> ((start + i) / AudioAsset::framesPerPeak);
                asset->channelPeaks[0][idx] = AudioAsset::PeakStats::pack (lo0, hi0, static_cast<float> (std::sqrt (sumSq0 / count)));
                if (stereo)
                    asset->channelPeaks[1][idx] = AudioAsset::PeakStats::pack (lo1, hi1, static_cast<float> (std::sqrt (sumSq1 / count)));
            }
        }
        for (auto& out : outs)
        {
            out->flush();
            if (out->getStatus().failed())
            {
                error = "the disk is full (audio cache)";
                return nullptr;
            }
        }
        outs.clear();

        std::vector<float*> pointers;
        for (const auto& file : backing->files)
        {
            auto map = std::make_unique<juce::MemoryMappedFile> (file, juce::MemoryMappedFile::readOnly);
            if (map->getData() == nullptr || map->getSize() < static_cast<size_t> (frames) * sizeof (float))
            {
                error = "cannot map " + file.getFullPathName().toStdString();
                return nullptr;
            }
            // The pages are read-only: nothing writes through an asset's buffer (assets are shared as const).
            pointers.push_back (static_cast<float*> (map->getData()));
            backing->maps.push_back (std::move (map));
        }
        asset->buffer.setDataToReferTo (pointers.data(), channels, frames);
        asset->streamedBytes = static_cast<std::int64_t> (frames) * channels * static_cast<std::int64_t> (sizeof (float));
        asset->backing = std::move (backing);
        return asset;
    }

    void touch (const AudioAsset& asset, std::int64_t startFrame, std::int64_t count) noexcept
    {
        const auto frames = static_cast<std::int64_t> (asset.buffer.getNumSamples());
        const auto from = std::clamp<std::int64_t> (startFrame, 0, frames);
        const auto to = std::clamp<std::int64_t> (startFrame + count, 0, frames);
        constexpr std::int64_t floatsPerPage = 4096 / sizeof (float);
        float sink = 0.0f;
        for (int ch = 0; ch < asset.buffer.getNumChannels(); ++ch)
        {
            const auto* data = asset.buffer.getReadPointer (ch);
            for (auto i = from; i < to; i += floatsPerPage)
                sink += data[i];
            if (to > from)
                sink += data[to - 1];
        }
        [[maybe_unused]] volatile float keep = sink;   // the reads must happen
    }
}
