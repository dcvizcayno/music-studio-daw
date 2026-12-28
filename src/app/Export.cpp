#include "Export.h"

#include <ms/dsp/Loudness.h>
#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Scales.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>
#include <unordered_map>

namespace ms::app
{
    namespace
    {
        constexpr int block = 512;

        struct Range
        {
            double from = 0.0, to = 0.0;
            juce::int64 samples = 0;   ///< what the file holds
            juce::int64 tail = 0;      ///< the ring-out rendered after the range (all of it for leave, wrapped for wrap)
            TailMode mode = TailMode::leave;
        };

        Range makeRange (const model::Project& song, double from, double to, double tailSeconds, TailMode mode, double sampleRate)
        {
            Range r;
            r.from = std::max (0.0, from);
            r.to = std::max (r.from, to);
            r.mode = mode;
            const auto body = static_cast<juce::int64> (song.secondsBetween (r.from, r.to) * sampleRate);
            r.tail = mode == TailMode::cut ? 0 : static_cast<juce::int64> (std::max (0.0, tailSeconds) * sampleRate);
            r.samples = mode == TailMode::leave ? body + r.tail : body;
            return r;
        }

        Range rangeFor (const model::Project& song, const ExportOptions& o)
        {
            const auto from = std::max (0.0, o.fromBeat);
            const auto to = o.toBeat >= 0.0 ? o.toBeat : song.contentEndBeat();
            return makeRange (song, from, std::max (to, from), o.tailSeconds, o.tail, o.sampleRate);
        }

        /** Plays [from, to) plus `total` samples through a private player, handing each block to
            `sink`. Returns false if `sink` asked to stop. */
        bool play (const model::Project& song, const Range& range, juce::int64 total, double sampleRate,
                   const engine::PluginLoadPolicy& pluginPolicy,
                   const std::function<bool (juce::AudioBuffer<float>&, int)>& sink)
        {
            auto copy = song;
            copy.loopEnabled = false;   // once through, then let tails ring out

            auto player = std::make_unique<engine::ProjectPlayer>();
            player->setPluginLoadPolicy (pluginPolicy);
            player->prepare (sampleRate, block);
            player->setProject (copy);
            player->setPlayheadBeat (range.from);
            player->play();

            juce::AudioBuffer<float> buffer (2, block);
            const juce::MidiBuffer none;

            // Delay compensation (ADR-0069): what effects with look-ahead delay the whole mix by
            // is played first and dropped, so the file starts with the song's first sample.
            for (auto skip = static_cast<juce::int64> (player->outputLatencySamples()); skip > 0; skip -= block)
            {
                const auto n = static_cast<int> (std::min<juce::int64> (block, skip));
                buffer.clear();
                player->process (buffer.getArrayOfWritePointers(), 2, n, none);
            }

            for (juce::int64 done = 0; done < total; done += block)
            {
                const auto n = static_cast<int> (std::min<juce::int64> (block, total - done));
                buffer.clear();
                if (player->playheadBeat() >= range.to && player->isPlaying())
                    player->stop();   // song over: notes release, tails continue
                player->process (buffer.getArrayOfWritePointers(), 2, n, none);
                if (! sink (buffer, n))
                    return false;
            }
            player->collectGarbage();
            return true;
        }

        /** Renders a range as its tail mode says, handing each block of the file to `sink`.
            Wrap plays the song twice: once to catch the ring-out after the range, once to write
            the range with that ring-out added onto its start. */
        bool render (const model::Project& song, const Range& range, double sampleRate,
                     const engine::PluginLoadPolicy& pluginPolicy,
                     const std::function<bool (juce::AudioBuffer<float>&, int)>& sink)
        {
            if (range.mode != TailMode::wrap || range.tail <= 0 || range.samples <= 0)
                return play (song, range, range.samples, sampleRate, pluginPolicy, sink);

            juce::AudioBuffer<float> ringOut (2, static_cast<int> (range.tail));
            ringOut.clear();
            juce::int64 at = 0;
            play (song, range, range.samples + range.tail, sampleRate, pluginPolicy, [&] (juce::AudioBuffer<float>& b, int n)
            {
                for (int i = 0; i < n; ++i, ++at)
                    if (at >= range.samples)
                        for (int ch = 0; ch < 2; ++ch)
                            ringOut.setSample (ch, static_cast<int> (at - range.samples), b.getSample (ch, i));
                return true;
            });

            juce::int64 written = 0;
            return play (song, range, range.samples, sampleRate, pluginPolicy, [&] (juce::AudioBuffer<float>& b, int n)
            {
                // A ring-out longer than the range wraps round more than once.
                for (int i = 0; i < n; ++i)
                    for (juce::int64 t = written + i; t < range.tail; t += range.samples)
                        for (int ch = 0; ch < 2; ++ch)
                            b.addSample (ch, i, ringOut.getSample (ch, static_cast<int> (t)));
                written += n;
                return sink (b, n);
            });
        }

        using Metadata = std::unordered_map<juce::String, juce::String>;

        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        /** The tags JUCE's own writers can carry: RIFF INFO for WAV, the fixed comment set for
            OGG. FLAC tags are added after writing, MP3 tags by LAME. */
        Metadata writerMetadata (ExportFormat format, const AudioTags& tags)
        {
            Metadata m;
            if (tags.empty())
                return m;
            auto add = [&m] (const char* key, const std::string& value)
            {
                auto& slot = m[key];
                slot = slot.isEmpty() ? u (value) : slot + "; " + u (value);
            };
            for (const auto& [name, value] : tags)
            {
                if (format == ExportFormat::wav)
                {
                    if (name == "TITLE")         add (juce::WavAudioFormat::riffInfoTitle, value);
                    else if (name == "ARTIST")   add (juce::WavAudioFormat::riffInfoArtist, value);
                    else if (name == "DATE")     add (juce::WavAudioFormat::riffInfoDateCreated, value);
                    else if (name == "COMPOSER") add (juce::WavAudioFormat::riffInfoMusicBy, value);
                    else if (name == "LYRICIST") add (juce::WavAudioFormat::riffInfoWrittenBy, value);
                    else if (name == "PRODUCER") add (juce::WavAudioFormat::riffInfoProducedBy, value);
                    else if (name == "ENGINEER") add (juce::WavAudioFormat::riffInfoEngineer, value);
                    else if (name == "COMMENT")  add (juce::WavAudioFormat::riffInfoComment2, value);
                    else if (name == "GENRE")    add (juce::WavAudioFormat::riffInfoGenre, value);
                    else if (name == "ENCODER")  add (juce::WavAudioFormat::riffInfoSoftware, value);
                    else if (name == "ALBUM")    add (juce::WavAudioFormat::riffInfoProductName, value);   // IPRD
                }
                else if (format == ExportFormat::ogg)
                {
                    if (name == "TITLE")         add (juce::OggVorbisAudioFormat::id3title, value);
                    else if (name == "ARTIST")   add (juce::OggVorbisAudioFormat::id3artist, value);
                    else if (name == "DATE")     add (juce::OggVorbisAudioFormat::id3date, value);
                    else if (name == "COMMENT")  add (juce::OggVorbisAudioFormat::id3comment, value);
                    else if (name == "ENCODER")  add (juce::OggVorbisAudioFormat::encoderName, value);
                    else if (name == "ALBUM")    add (juce::OggVorbisAudioFormat::id3album, value);
                }
            }
            if (format == ExportFormat::wav)
            {
                // Windows Explorer's built-in .wav property handler reads RIFF LIST/INFO only (and
                // hides Album artist, Publisher, URL, Disc, Album ID). Echo them in Comments too.
                for (const auto& [name, value] : tags)
                    if (! value.empty()
                        && (name == "ALBUMARTIST" || name == "PUBLISHER" || name == "URL"
                            || name == "TRACKNUMBER" || name == "DISCNUMBER" || name == "ALBUMID"))
                    {
                        auto& comment = m[juce::WavAudioFormat::riffInfoComment2];
                        if (comment.isNotEmpty()) comment += "\n";
                        const char* prefix = name == "ALBUMARTIST" ? "Album artist: "
                                           : name == "PUBLISHER"   ? "Publisher: "
                                           : name == "URL"         ? "URL: "
                                           : name == "TRACKNUMBER" ? "Track: "
                                           : name == "DISCNUMBER"  ? "Disc: "
                                           : "Album ID: ";
                        comment += prefix + u (value);
                    }
            }
            return m;
        }

        std::unique_ptr<juce::AudioFormatWriter> makeWriter (ExportFormat format, std::unique_ptr<juce::OutputStream>& stream,
                                                             double sampleRate, int bits, int oggQuality, const Metadata& metadata = {})
        {
            auto options = juce::AudioFormatWriterOptions{}.withSampleRate (sampleRate).withNumChannels (2).withMetadataValues (metadata);
            switch (format)
            {
                case ExportFormat::wav:
                case ExportFormat::mp3:   // MP3 goes through a WAV that LAME encodes
                {
                    juce::WavAudioFormat wav;
                    if (bits == 32)
                        options = options.withBitsPerSample (32).withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
                    else
                        options = options.withBitsPerSample (bits == 16 ? 16 : 24);
                    return wav.createWriterFor (stream, options);
                }
                case ExportFormat::flac:
                {
                    juce::FlacAudioFormat flac;
                    return flac.createWriterFor (stream, options.withBitsPerSample (bits == 16 ? 16 : 24).withQualityOptionIndex (5));
                }
                case ExportFormat::ogg:
                {
                    juce::OggVorbisAudioFormat ogg;
                    return ogg.createWriterFor (stream, options.withBitsPerSample (16).withQualityOptionIndex (std::clamp (oggQuality, 0, 10)));
                }
                case ExportFormat::aiff:
                {
                    juce::AiffAudioFormat aiff;
                    return aiff.createWriterFor (stream, options.withBitsPerSample (bits == 16 ? 16 : 24));
                }
            }
            return nullptr;
        }

        int integerBits (const ExportOptions& o)
        {
            switch (o.format)
            {
                case ExportFormat::wav:  return o.bitDepth == 32 ? 0 : (o.bitDepth == 16 ? 16 : 24);
                case ExportFormat::flac: return o.bitDepth == 16 ? 16 : 24;
                case ExportFormat::aiff: return o.bitDepth == 16 ? 16 : 24;
                case ExportFormat::mp3:  return 24;
                case ExportFormat::ogg:  return 0;   // the encoder takes floats
            }
            return 0;
        }

        /** Renders one file (the mix or a stem) with `gainDb`, measuring as it goes, then verifies
            embedded Song Info on the temp file before replacing `target` and re-verifies `target`. */
        /** Windows Explorer's WAV property handler only reads RIFF LIST/INFO metadata when the
            LIST/INFO chunk appears after the audio data chunk (whereas JUCE's WavAudioFormat writes
            LIST/INFO before data). Relocate LIST/INFO after data for standard RIFF WAVs while
            copying all other chunks (including audio data) byte-for-byte, fixing GENR->IGNR and
            appending ITRK/IPUB/IURL subchunks. Skips RF64 (>4 GB). */
        core::Result relocateWavInfoAfterData (const juce::File& file, const AudioTags& tags)
        {
            struct ChunkSpan
            {
                juce::int64 offset = 0;
                juce::int64 paddedSize = 0;
                bool isListInfo = false;
                bool isData = false;
            };

            std::vector<ChunkSpan> chunks;
            bool needsRelocate = false;
            {
                auto in = file.createInputStream();
                if (in == nullptr)
                    return core::Result::failure ("Could not open WAV file to order RIFF metadata.");
                const auto fileSize = in->getTotalLength();
                if (fileSize < 12 || fileSize > static_cast<juce::int64> (0xFFFFFFF0ULL))
                    return core::Result::success();

                char hdr[12] {};
                if (in->read (hdr, 12) != 12)
                    return core::Result::success();
                if (std::memcmp (hdr, "RIFF", 4) != 0 || std::memcmp (hdr + 8, "WAVE", 4) != 0)
                    return core::Result::success();   // RF64 or non-RIFF WAV: leave untouched

                juce::int64 pos = 12;
                int dataIdx = -1;
                int firstListInfoIdx = -1;
                while (pos + 8 <= fileSize)
                {
                    in->setPosition (pos);
                    std::uint8_t chdr[8] {};
                    if (in->read (chdr, 8) != 8)
                        return core::Result::success();
                    const auto payloadSize = static_cast<juce::int64> (
                        static_cast<std::uint32_t> (chdr[4])
                        | (static_cast<std::uint32_t> (chdr[5]) << 8)
                        | (static_cast<std::uint32_t> (chdr[6]) << 16)
                        | (static_cast<std::uint32_t> (chdr[7]) << 24));
                    const juce::int64 paddedPayload = payloadSize + (payloadSize & 1);
                    const juce::int64 chunkEnd = pos + 8 + paddedPayload;
                    if (chunkEnd > fileSize)
                    {
                        // Handle unpadded final odd chunk if present at EOF.
                        if (pos + 8 + payloadSize == fileSize)
                        {
                            ChunkSpan span { pos, 8 + payloadSize, false, std::memcmp (chdr, "data", 4) == 0 };
                            if (span.isData && dataIdx < 0)
                                dataIdx = static_cast<int> (chunks.size());
                            chunks.push_back (span);
                            break;
                        }
                        return core::Result::success();
                    }

                    bool isListInfo = false;
                    if (std::memcmp (chdr, "LIST", 4) == 0 && payloadSize >= 4)
                    {
                        char listType[4] {};
                        if (in->read (listType, 4) == 4 && std::memcmp (listType, "INFO", 4) == 0)
                            isListInfo = true;
                    }
                    const bool isData = (std::memcmp (chdr, "data", 4) == 0);
                    if (isListInfo && firstListInfoIdx < 0)
                        firstListInfoIdx = static_cast<int> (chunks.size());
                    if (isData && dataIdx < 0)
                        dataIdx = static_cast<int> (chunks.size());

                    chunks.push_back ({ pos, 8 + paddedPayload, isListInfo, isData });
                    pos = chunkEnd;
                }

                needsRelocate = (firstListInfoIdx >= 0 && dataIdx >= 0 && firstListInfoIdx < dataIdx);
            }

            // Build any extra RIFF INFO subchunks that JUCE's WavAudioFormat does not write natively
            // (ITRK -> Windows Explorer "#", IPUB -> Publisher, IURL -> URL).
            std::vector<char> extraInfoSubs;
            auto appendInfoSub = [&extraInfoSubs] (const char id[4], const std::string& val)
            {
                if (val.empty())
                    return;
                const std::uint32_t sz = static_cast<std::uint32_t> (val.size() + 1);
                extraInfoSubs.insert (extraInfoSubs.end(), id, id + 4);
                extraInfoSubs.push_back (static_cast<char> (sz & 0xffu));
                extraInfoSubs.push_back (static_cast<char> ((sz >> 8) & 0xffu));
                extraInfoSubs.push_back (static_cast<char> ((sz >> 16) & 0xffu));
                extraInfoSubs.push_back (static_cast<char> ((sz >> 24) & 0xffu));
                extraInfoSubs.insert (extraInfoSubs.end(), val.begin(), val.end());
                extraInfoSubs.push_back ('\0');
                if ((sz & 1u) != 0)
                    extraInfoSubs.push_back ('\0');
            };
            for (const auto& [name, value] : tags)
            {
                if (name == "TRACKNUMBER")    appendInfoSub ("ITRK", value);
                else if (name == "PUBLISHER") appendInfoSub ("IPUB", value);
                else if (name == "URL")       appendInfoSub ("IURL", value);
            }

            if (! needsRelocate && extraInfoSubs.empty())
                return core::Result::success();

            juce::TemporaryFile out (file);
            {
                auto in = file.createInputStream();
                auto dest = out.getFile().createOutputStream();
                if (in == nullptr || dest == nullptr)
                    return core::Result::failure ("Could not rewrite WAV metadata trailer.");

                bool anyListInfo = false;
                for (const auto& c : chunks)
                    if (c.isListInfo)
                        anyListInfo = true;

                // Ensure every relocated chunk has even alignment if an unpadded final chunk preceded it.
                juce::int64 finalPayload = 4;
                for (const auto& c : chunks)
                    if (! c.isListInfo)
                        finalPayload += c.paddedSize + (c.paddedSize & 1);
                bool addedExtra = false;
                for (const auto& c : chunks)
                    if (c.isListInfo)
                    {
                        auto sz = c.paddedSize + (c.paddedSize & 1);
                        if (! addedExtra && ! extraInfoSubs.empty())
                        {
                            sz += static_cast<juce::int64> (extraInfoSubs.size());
                            addedExtra = true;
                        }
                        finalPayload += sz;
                    }
                if (! anyListInfo && ! extraInfoSubs.empty())
                    finalPayload += 12 + static_cast<juce::int64> (extraInfoSubs.size());
                if (finalPayload > static_cast<juce::int64> (0xFFFFFFFFULL))
                    return core::Result::success();

                dest->write ("RIFF", 4);
                dest->writeInt (static_cast<int> (static_cast<std::uint32_t> (finalPayload)));
                dest->write ("WAVE", 4);

                std::vector<char> buf (65536);
                bool wroteExtra = false;
                auto copySpan = [&] (const ChunkSpan& span) -> bool
                {
                    if (! in->setPosition (span.offset))
                        return false;
                    if (span.isListInfo && span.paddedSize >= 12 && span.paddedSize <= 4 * 1024 * 1024)
                    {
                        // JUCE writes GENR. Windows reads IGNR. Edit INFO subchunk IDs and append ITRK/IPUB/IURL.
                        std::vector<char> list (static_cast<size_t> (span.paddedSize));
                        if (in->read (list.data(), static_cast<int> (list.size())) != span.paddedSize)
                            return false;
                        for (size_t pos = 12; pos + 8 <= list.size();)
                        {
                            auto* key = list.data() + pos;
                            const auto n = static_cast<size_t> (juce::ByteOrder::littleEndianInt (key + 4));
                            if (n > list.size() - pos - 8) return false;
                            if (std::memcmp (key, "GENR", 4) == 0) std::memcpy (key, "IGNR", 4);
                            // Legacy Windows INFO reads ANSI. Keep exact Unicode in the ID3 chunk.
                            if (std::memcmp (key, "INAM", 4) == 0 || std::memcmp (key, "IPRD", 4) == 0
                                || std::memcmp (key, "IART", 4) == 0)
                            {
                                auto* text = key + 8;
                                size_t w = 0;
                                for (size_t r = 0; r < n; ++r)
                                {
                                    if (r + 3 <= n && std::memcmp (text + r, "\xe2\x80\x99", 3) == 0)
                                    {
                                        text[w++] = static_cast<char> (0x92);
                                        r += 2;
                                    }
                                    else text[w++] = text[r];
                                }
                                std::fill (text + w, text + n, 0);
                            }
                            pos += 8 + n + (n & 1u);
                        }
                        if ((list.size() & 1u) != 0)
                            list.push_back ('\0');
                        if (! wroteExtra && ! extraInfoSubs.empty())
                        {
                            list.insert (list.end(), extraInfoSubs.begin(), extraInfoSubs.end());
                            const auto newPayload = static_cast<std::uint32_t> (list.size() - 8);
                            list[4] = static_cast<char> (newPayload & 0xffu);
                            list[5] = static_cast<char> ((newPayload >> 8) & 0xffu);
                            list[6] = static_cast<char> ((newPayload >> 16) & 0xffu);
                            list[7] = static_cast<char> ((newPayload >> 24) & 0xffu);
                            wroteExtra = true;
                        }
                        return dest->write (list.data(), list.size());
                    }
                    juce::int64 remaining = span.paddedSize;
                    while (remaining > 0)
                    {
                        const auto want = static_cast<int> (std::min<juce::int64> (remaining, static_cast<juce::int64> (buf.size())));
                        const auto got = in->read (buf.data(), want);
                        if (got != want)
                            return false;
                        if (! dest->write (buf.data(), static_cast<size_t> (got)))
                            return false;
                        remaining -= got;
                    }
                    if ((span.paddedSize & 1) != 0)
                        if (! dest->writeByte (0))
                            return false;
                    return true;
                };

                for (const auto& c : chunks)
                    if (! c.isListInfo && ! copySpan (c))
                        return core::Result::failure ("Failed copying WAV audio chunks while relocating metadata.");
                for (const auto& c : chunks)
                    if (c.isListInfo && ! copySpan (c))
                        return core::Result::failure ("Failed writing trailing WAV LIST/INFO metadata.");
                if (! anyListInfo && ! extraInfoSubs.empty())
                {
                    dest->write ("LIST", 4);
                    dest->writeInt (static_cast<int> (4 + static_cast<std::uint32_t> (extraInfoSubs.size())));
                    dest->write ("INFO", 4);
                    if (! dest->write (extraInfoSubs.data(), extraInfoSubs.size()))
                        return core::Result::failure ("Failed writing new WAV LIST/INFO metadata.");
                }
                dest->flush();
            }

            if (! out.overwriteTargetFileWithTemporary())
                return core::Result::failure ("Could not finalize WAV metadata trailer.");
            return core::Result::success();
        }

        core::Result writeOne (const model::Project& song, const Range& range, const juce::File& target, const ExportOptions& o,
                               float gainDb, LoudnessReport* report, const std::string& outputLabel,
                               MetadataTestFault effectiveFault, FileMetadataReport* metaOut, bool* metaFailedOut,
                               const std::function<bool (juce::int64)>& advance)
        {
            target.getParentDirectory().createDirectory();
            const bool mp3 = o.format == ExportFormat::mp3;
            const auto wavFile = mp3 ? juce::File::createTempFile (".wav") : juce::File();
            const juce::ScopeGuard removeWav { [&wavFile] { if (wavFile != juce::File()) wavFile.deleteFile(); } };

            juce::TemporaryFile temp (target);
            const auto writeTo = mp3 ? wavFile : temp.getFile();
            std::unique_ptr<juce::OutputStream> stream = writeTo.createOutputStream();
            if (stream == nullptr)
                return core::Result::failure ("Cannot write " + target.getFullPathName().toStdString());
            const auto bits = integerBits (o);
            const auto expectedInfo = model::sanitised (song.info);
            const auto tagContext = exportTagContext (song);
            auto tags = songTags (expectedInfo, tagContext);
            if (effectiveFault == MetadataTestFault::dropAllTags)
                tags.clear();
            else if (effectiveFault == MetadataTestFault::corruptTitle)
                for (auto& [k, v] : tags)
                    if (k == "TITLE")
                        v = "CORRUPTED_TITLE_MISMATCH";

            auto writer = makeWriter (o.format, stream, o.sampleRate, o.format == ExportFormat::wav ? o.bitDepth : bits, o.oggQualityIndex,
                                      mp3 ? Metadata {} : writerMetadata (o.format, tags));
            if (writer == nullptr)
                return core::Result::failure ("Could not create a writer for " + target.getFileName().toStdString());

            const auto gain = juce::Decibels::decibelsToGain (gainDb, -200.0f);
            const auto lsb = bits > 0 ? 1.0f / static_cast<float> (1 << (bits - 1)) : 0.0f;
            std::mt19937 rng (0x5eedu);   // fixed seed: the same song exports the same bytes
            std::uniform_real_distribution<float> uni (-0.5f, 0.5f);

            dsp::LoudnessMeter meter;
            meter.prepare (o.sampleRate);
            float samplePeak = 0.0f, maxShort = -70.0f, maxMomentary = -70.0f;
            juce::int64 clipped = 0, measured = 0;
            bool writeFailed = false;
            // Maxima count only full windows: a short-term value from the first second is one
            // kick drum, not the song's loudness.
            const auto fullShort = static_cast<juce::int64> (3.0 * o.sampleRate);
            const auto fullMomentary = static_cast<juce::int64> (0.4 * o.sampleRate);

            const auto finished = render (song, range, o.sampleRate, o.pluginPolicy, [&] (juce::AudioBuffer<float>& buffer, int n)
            {
                buffer.applyGain (0, n, gain);
                if (report != nullptr)
                {
                    meter.process (buffer.getReadPointer (0), buffer.getReadPointer (1), n);
                    measured += n;
                    const auto r = meter.reading();
                    if (measured >= fullShort)
                        maxShort = std::max (maxShort, r.shortTerm);
                    if (measured >= fullMomentary)
                        maxMomentary = std::max (maxMomentary, r.momentary);
                    for (int c = 0; c < 2; ++c)
                    {
                        const auto* d = buffer.getReadPointer (c);
                        for (int i = 0; i < n; ++i)
                        {
                            const auto a = std::abs (d[i]);
                            samplePeak = std::max (samplePeak, a);
                            if (a >= 1.0f)
                                ++clipped;
                        }
                    }
                }
                if (o.dither && lsb > 0.0f)
                    for (int c = 0; c < 2; ++c)
                    {
                        auto* d = buffer.getWritePointer (c);
                        for (int i = 0; i < n; ++i)
                            d[i] += (uni (rng) + uni (rng)) * lsb;   // TPDF: triangular, 1 LSB either side
                    }
                if (! writer->writeFromAudioSampleBuffer (buffer, 0, n))
                {
                    writeFailed = true;
                    return false;
                }
                return ! advance || advance (n);
            });
            writer.reset();

            if (! finished)
                return core::Result::failure (writeFailed ? "Writing failed (is the disk full?)." : "Export cancelled.");

            if (mp3)
            {
                if (! o.lameExecutable.existsAsFile())
                    return core::Result::failure ("MP3 needs the free LAME encoder. Install it (for example from your package manager) and try again.");
                juce::ChildProcess lame;
                juce::StringArray args { o.lameExecutable.getFullPathName(), "--quiet", "--cbr", "-b",
                                         juce::String (std::clamp (o.mp3Kbps, 32, 320)), "-q", "2" };
                args.addArray (lameTagArguments (tags));
                args.add (wavFile.getFullPathName());
                args.add (temp.getFile().getFullPathName());
               #if JUCE_WINDOWS
                const bool started = lame.start (formatWindowsCommandLine (args), 0);
               #else
                const bool started = lame.start (args, 0);
               #endif
                if (! started || ! lame.waitForProcessToFinish (10 * 60 * 1000) || lame.getExitCode() != 0
                    || temp.getFile().getSize() <= 0)
                    return core::Result::failure ("The LAME encoder failed to make the MP3.");
            }

            if (o.format == ExportFormat::wav && ! tags.empty())
            {
                if (auto r = relocateWavInfoAfterData (temp.getFile(), tags); r.failed())
                    return r;
                // ID3v2.3 chunk (UTF-16LE with BOM) gives ID3-aware players full Unicode, Album artist,
                // Publisher, URL (WOAR + WXXX), Track/Disc, Album ID and BPM (ADR-0202).
                if (auto r = writeWavId3Chunk (temp.getFile(), tags, nullptr); r.failed())
                    return r;
            }

            if (o.format == ExportFormat::aiff && ! tags.empty())
                if (auto r = writeAiffId3Chunk (temp.getFile(), tags); r.failed())
                    return r;

            if (o.format == ExportFormat::ogg && ! tags.empty())
                if (auto r = writeOggComments (temp.getFile(), tags); r.failed())
                    return r;

            if (o.format == ExportFormat::mp3 && ! tags.empty())
                if (auto r = appendMp3Id3Frames (temp.getFile(), tags); r.failed())
                    return r;

            if (o.format == ExportFormat::flac && ! tags.empty())
                if (auto r = writeFlacTags (temp.getFile(), tags); r.failed())
                    return r;

            if (effectiveFault == MetadataTestFault::corruptUnreadable)
                temp.getFile().replaceWithData ("BAD!", 4);

            // Stage 1 verification (off UI/audio threads, BEFORE overwriting any existing master!).
            auto preCheck = verifyExportedFileMetadata (temp.getFile(), o.format, expectedInfo, outputLabel, tagContext);
            preCheck.file = target;
            if ((preCheck.criticalMismatch || preCheck.status == MetadataVerificationStatus::unverified)
                && ! o.allowUnverifiedWrite)
            {
                if (metaOut != nullptr)
                    *metaOut = preCheck;
                if (metaFailedOut != nullptr)
                    *metaFailedOut = true;
                const std::string reason = preCheck.status == MetadataVerificationStatus::unverified
                    ? ("Metadata verification could not read back " + target.getFileName().toStdString()
                       + (preCheck.readError.empty() ? "" : ": " + preCheck.readError))
                    : ("Metadata verification failed for " + target.getFileName().toStdString()
                       + ": required Title or Artist did not survive in the exported file.");
                return core::Result::failure (reason + " Any existing file at the destination was preserved.");
            }

            if (! temp.overwriteTargetFileWithTemporary())
                return core::Result::failure ("Could not replace " + target.getFullPathName().toStdString());

            // Stage 2 verification: reopen the actual delivered destination file to confirm delivery.
            auto finalCheck = verifyExportedFileMetadata (target, o.format, expectedInfo, outputLabel, tagContext);
            if (metaOut != nullptr)
                *metaOut = finalCheck;
            if ((finalCheck.criticalMismatch || finalCheck.status == MetadataVerificationStatus::unverified)
                && ! o.allowUnverifiedWrite)
            {
                if (metaFailedOut != nullptr)
                    *metaFailedOut = true;
                return core::Result::failure ("Delivered file " + target.getFileName().toStdString()
                                              + " failed final metadata verification: " + finalCheck.summaryText());
            }

            if (report != nullptr)
            {
                const auto r = meter.reading();
                report->seconds = static_cast<double> (range.samples) / o.sampleRate;
                report->integratedLufs = r.integrated;
                report->truePeakDbtp = r.truePeakDb;
                report->maxShortTermLufs = maxShort;
                report->maxMomentaryLufs = maxMomentary;
                report->samplePeakDbfs = juce::Decibels::gainToDecibels (samplePeak, -120.0f);
                report->loudnessRange = r.range;
                report->clippedSamples = clipped;
            }
            return core::Result::success();
        }

    }

    bool renderSong (const model::Project& song, double fromBeat, double toBeat, double tailSeconds, double sampleRate,
                     const std::function<bool (juce::AudioBuffer<float>&, int)>& sink,
                     const engine::PluginLoadPolicy& pluginPolicy)
    {
        return render (song, makeRange (song, fromBeat, toBeat, tailSeconds, TailMode::leave, sampleRate), sampleRate, pluginPolicy, sink);
    }

    const char* extensionFor (ExportFormat f) noexcept
    {
        switch (f)
        {
            case ExportFormat::wav:  return ".wav";
            case ExportFormat::flac: return ".flac";
            case ExportFormat::ogg:  return ".ogg";
            case ExportFormat::mp3:  return ".mp3";
            case ExportFormat::aiff: return ".aiff";
        }
        return ".wav";
    }

    juce::String exportStamp (juce::Time when)
    {
        return when.formatted (" - %m%d%Y%H%M");
    }

    juce::String exportStampOf (const juce::String& name)
    {
        constexpr int digits = 12, length = digits + 3;
        const auto end = name.substring (name.length() - length);
        const auto number = end.substring (3);
        if (name.length() < length || ! end.startsWith (" - ") || number.length() != digits || ! number.containsOnly ("0123456789"))
            return {};
        const auto month = number.substring (0, 2).getIntValue(), day = number.substring (2, 4).getIntValue();
        const auto hour = number.substring (8, 10).getIntValue(), minute = number.substring (10, 12).getIntValue();
        return month >= 1 && month <= 12 && day >= 1 && day <= 31 && hour <= 23 && minute <= 59 ? end : juce::String();
    }

    juce::String withoutExportStamp (const juce::String& name)
    {
        return name.dropLastCharacters (exportStampOf (name).length());
    }

    juce::File stampedExportFile (const juce::File& folder, const juce::String& name, const juce::String& extension, juce::Time when)
    {
        const auto stamp = exportStamp (when);
        auto file = folder.getChildFile (name + stamp + extension);
        for (int n = 2; file.exists(); ++n)
            file = folder.getChildFile (name + " (" + juce::String (n) + ")" + stamp + extension);
        return file;
    }

    juce::File stampedExportChoice (const juce::File& chosen, const juce::String& extension, juce::Time when)
    {
        // Only a real audio extension is dropped, so "Song v1.5" keeps its ".5".
        const bool hasExtension = chosen.hasFileExtension ("wav;flac;ogg;mp3;aif;aiff") || chosen.hasFileExtension (extension);
        const auto name = hasExtension ? chosen.getFileNameWithoutExtension() : chosen.getFileName();
        return exportStampOf (name).isNotEmpty() ? chosen.getSiblingFile (name + extension)
                                                 : stampedExportFile (chosen.getParentDirectory(), name, extension, when);
    }

    juce::String stemFileName (const std::string& pattern, const juce::String& project, int number,
                               const std::string& name, const char* kind, double bpm)
    {
        auto text = juce::String::fromUTF8 (pattern.c_str());
        if (text.trim().isEmpty())
            text = "{project} - {name}";
        text = text.replace ("{project}", project)
                   .replace ("{n}", juce::String (number).paddedLeft ('0', 2))
                   .replace ("{name}", juce::String::fromUTF8 (name.c_str()))
                   .replace ("{kind}", kind)
                   .replace ("{bpm}", juce::String (juce::roundToInt (bpm)))
                   .replace ("{date}", juce::Time::getCurrentTime().formatted ("%Y-%m-%d"));
        // No folders: separators would write outside the export folder.
        auto safe = juce::File::createLegalFileName (text.replaceCharacters ("/\\", "--")).trim();
        while (safe.startsWith ("."))
            safe = safe.substring (1);
        return safe.isNotEmpty() ? safe : "Stem " + juce::String (number).paddedLeft ('0', 2);
    }

    std::vector<int> busStemChannels (const model::Project& song)
    {
        const auto n = static_cast<int> (song.mixer.size());
        std::vector<bool> fed (static_cast<size_t> (std::max (n, 0)), false);
        for (const auto& t : song.tracks)
            if (t.mixerChannel > 0 && t.mixerChannel < n && ! t.clips.empty())
                fed[static_cast<size_t> (t.mixerChannel)] = true;
        for (const auto& i : song.instruments)
        {
            if (i.mixerChannel > 0 && i.mixerChannel < n)
                fed[static_cast<size_t> (i.mixerChannel)] = true;
            if (i.drummer)   // Mr Drummer's pads can have channels of their own (ADR-0226)
                for (const auto& pad : i.drummer->pads)
                    if (pad.output > 0 && pad.output < n)
                        fed[static_cast<size_t> (pad.output)] = true;
        }
        for (const auto& pad : song.looper.pads)
            if (! pad.audioFile.empty() && pad.mixerChannel > 0 && pad.mixerChannel < n)
                fed[static_cast<size_t> (pad.mixerChannel)] = true;
        // Anything a fed channel flows into is fed too (outputs and sends, in processing order).
        const auto graph = song.mixGraph();
        for (const auto c : graph.order)
            if (c > 0 && c < n && fed[static_cast<size_t> (c)])
                for (const auto& [from, to] : graph.edges)
                    if (from == c && to > 0 && to < n)
                        fed[static_cast<size_t> (to)] = true;
        std::vector<int> out;
        for (int c = 1; c < n; ++c)
        {
            const auto& m = song.mixer[static_cast<size_t> (c)];
            if (fed[static_cast<size_t> (c)] && m.output == 0 && m.directOut == 0)
                out.push_back (c);
        }
        return out;
    }

    std::vector<std::string> retiredEffectWarnings (const model::Project& project)
    {
        std::vector<std::string> out;
        for (const auto& slot : project.retiredNativeEffectSlots())
            out.push_back (slot + " is inactive (dry pass-through); rendered audio may differ.");
        return out;
    }

    ExportResult exportSong (const model::Project& original, const juce::File& target, const ExportOptions& o,
                             const std::function<bool (float)>& progress)
    {
        // The master's effects are kept or left out separately for the mix and the stems.
        auto withoutMasterEffects = [] (model::Project p)
        {
            if (! p.mixer.empty())
                p.mixer[0].effects.clear();
            return p;
        };
        const auto song = o.masterEffects ? original : withoutMasterEffects (original);
        const auto stemSong = o.masterEffectsOnStems ? original : withoutMasterEffects (original);

        ExportResult out;
        out.warnings = retiredEffectWarnings (song);
        if (o.sampleRate < 8000.0 || o.sampleRate > 192000.0)
        {
            out.result = core::Result::failure ("Unsupported sample rate.");
            return out;
        }
        if (o.format == ExportFormat::mp3 && ! o.lameExecutable.existsAsFile())
        {
            out.result = core::Result::failure ("MP3 needs the free LAME encoder, which was not found. Install it (for example "
                                                "\"lame\" from your package manager or Homebrew) and try again, or export WAV or FLAC.");
            return out;
        }

        if (o.format == ExportFormat::mp3 && o.sampleRate > 48000.0)
        {
            out.result = core::Result::failure ("MP3 cannot hold sample rates above 48 kHz. Choose 44.1 or 48 kHz, or export WAV or FLAC.");
            return out;
        }

        const auto range = rangeFor (song, o);
        if (range.samples <= 0)
        {
            out.result = core::Result::failure (o.toBeat >= 0.0 && song.contentEndBeat() > 0.0 && ! song.tracks.empty()
                                                    ? "Nothing to export: the chosen range is empty. Set a loop or select a time range, or export the whole song."
                                                    : "Nothing to export: the song is empty.");
            return out;
        }

        // Stems: songs that each play one part, through the same mixer.
        struct Stem
        {
            model::Project song;
            std::string name;
            const char* kind;
        };
        std::vector<Stem> stems;
        if (o.stems == StemMode::tracks)
        {
            for (const auto& t : stemSong.tracks)
                if (! t.clips.empty() && ! t.muted)
                {
                    auto solo = stemSong;
                    for (auto& other : solo.tracks)
                        other.solo = other.id == t.id;
                    stems.push_back ({ std::move (solo), t.name, "track" });
                }
        }
        else if (o.stems == StemMode::buses)
        {
            const auto channels = busStemChannels (stemSong);
            // Sources that play straight into the master (channel 0) are on no bus: keep them out
            // of every bus stem and give them a stem of their own, so the stems add up to the mix.
            auto silenceDirect = [] (model::Project& p)
            {
                for (auto& t : p.tracks)
                    if (t.mixerChannel == 0)
                        t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(),
                                                       [] (const model::Clip& c) { return c.kind == model::ClipKind::audio; }),
                                       t.clips.end());
                for (auto& i : p.instruments)
                {
                    if (i.drummer)
                    {
                        // Only the pads that go straight to the master; the others have a bus. Turned
                        // down, not muted, so their hits still choke the pads that are heard.
                        for (auto& pad : i.drummer->pads)
                            if (pad.output == 0 || (pad.output < 0 && i.mixerChannel == 0))
                                pad.volume = 0.0f;
                    }
                    else if (i.mixerChannel == 0)
                        i.muted = true;
                }
                for (auto& pad : p.looper.pads)
                    if (pad.mixerChannel == 0)
                        pad.audioFile.clear();
            };
            for (const auto c : channels)
            {
                auto only = stemSong;
                for (const auto other : channels)
                    if (other != c)
                        only.mixer[static_cast<size_t> (other)].directOut = -1;   // silent: only this path reaches the master
                silenceDirect (only);
                const auto& name = stemSong.mixer[static_cast<size_t> (c)].name;
                stems.push_back ({ std::move (only), name.empty() ? "Channel " + std::to_string (c) : name, "bus" });
            }
            const bool direct = std::any_of (stemSong.tracks.begin(), stemSong.tracks.end(), [] (const model::Track& t)
                                             {
                                                 return t.mixerChannel == 0 && ! t.muted
                                                     && std::any_of (t.clips.begin(), t.clips.end(), [] (const model::Clip& c) { return c.kind == model::ClipKind::audio; });
                                             })
                             || std::any_of (stemSong.instruments.begin(), stemSong.instruments.end(), [] (const model::Instrument& i)
                                             {
                                                 return ! i.muted && (i.drummer ? std::any_of (i.drummer->pads.begin(), i.drummer->pads.end(), [&i] (const auto& pad)
                                                                                                  { return pad.output == 0 || (pad.output < 0 && i.mixerChannel == 0); })
                                                                                : i.mixerChannel == 0);
                                             })
                             || std::any_of (stemSong.looper.pads.begin(), stemSong.looper.pads.end(), [] (const auto& pad) { return pad.mixerChannel == 0 && ! pad.audioFile.empty(); });
            if (direct)
            {
                auto only = stemSong;
                for (const auto c : channels)
                    only.mixer[static_cast<size_t> (c)].directOut = -1;
                stems.push_back ({ std::move (only), "Direct to master", "bus" });
            }
        }

        const auto measurePasses = o.normalize != Normalize::off ? 1 : 0;
        const auto totalWork = static_cast<double> (range.samples) * static_cast<double> (1 + measurePasses + stems.size());
        double doneWork = 0.0;
        auto advance = [&] (juce::int64 n)
        {
            doneWork += static_cast<double> (n);
            return ! progress || progress (static_cast<float> (doneWork / totalWork));
        };

        // Pass 1 (normalizing only): measure the mix as it is.
        float gainDb = 0.0f;
        bool held = false;
        if (o.normalize != Normalize::off)
        {
            dsp::LoudnessMeter meter;
            meter.prepare (o.sampleRate);
            if (! render (song, range, o.sampleRate, o.pluginPolicy, [&] (juce::AudioBuffer<float>& b, int n)
                {
                    meter.process (b.getReadPointer (0), b.getReadPointer (1), n);
                    return advance (n);
                }))
            {
                out.result = core::Result::failure ("Export cancelled.");
                return out;
            }
            const auto r = meter.reading();
            if (r.truePeakDb <= -119.0f)
            {
                out.result = core::Result::failure ("The song is silent, so there is nothing to normalize.");
                return out;
            }
            const auto peakRoom = o.ceilingDbtp - r.truePeakDb;
            if (o.normalize == Normalize::peak)
                gainDb = peakRoom;
            else if (r.integrated <= -69.0f)
                gainDb = peakRoom;   // too quiet to gate: fall back to the peak
            else
            {
                gainDb = o.targetLufs - r.integrated;
                if (gainDb > peakRoom)
                {
                    gainDb = peakRoom;   // no limiter here: stop where the peaks reach the ceiling
                    held = true;
                }
            }
        }

        // The mix.
        LoudnessReport report;
        FileMetadataReport mixMeta;
        bool mixMetaFailed = false;
        const auto mixFault = o.testFault == MetadataTestFault::dropFirstStemTags ? MetadataTestFault::none : o.testFault;
        if (auto r = writeOne (song, range, target, o, gainDb, &report, "Mix", mixFault, &mixMeta, &mixMetaFailed, advance); r.failed())
        {
            if (mixMetaFailed)
            {
                out.metadataReports.push_back (std::move (mixMeta));
                out.metadataVerificationFailed = true;
            }
            out.result = r;
            return out;
        }
        report.gainDb = gainDb;
        report.heldByCeiling = held;
        report.masterLimiter = ! song.mixer.empty()
                            && std::any_of (song.mixer[0].effects.begin(), song.mixer[0].effects.end(),
                                            [] (const model::Effect& e) { return e.type == "limiter" && ! e.bypassed; });
        out.files.push_back (target);
        out.metadataReports.push_back (std::move (mixMeta));
        out.report = report;

        // Stems, with the mix's gain so they add up to it.
        // The mix's date and time go to the end of every stem's name too.
        const auto mixName = target.getFileNameWithoutExtension();
        const auto project = withoutExportStamp (mixName), stamp = exportStampOf (mixName);
        std::vector<juce::String> used;
        int number = 0;
        for (auto& stem : stems)
        {
            auto name = stemFileName (o.stemNames, project, ++number, stem.name, stem.kind, original.bpm) + stamp;
            for (int k = 2; std::find (used.begin(), used.end(), name.toLowerCase()) != used.end() || name == mixName; ++k)
                name = stemFileName (o.stemNames, project, number, stem.name, stem.kind, original.bpm) + " (" + juce::String (k) + ")" + stamp;
            used.push_back (name.toLowerCase());
            const auto file = target.getSiblingFile (name + extensionFor (o.format));
            auto& stemTitle = stem.song.info[model::SongField::title];
            if (! stemTitle.empty())
                stemTitle = model::cleanSongText (stemTitle + " (" + stem.name + ")");
            FileMetadataReport stemMeta;
            bool stemMetaFailed = false;
            const auto stemFault = (o.testFault == MetadataTestFault::dropFirstStemTags && number == 1)
                                       ? MetadataTestFault::dropAllTags
                                       : MetadataTestFault::none;
            if (auto r = writeOne (stem.song, range, file, o, gainDb, nullptr, "Stem: " + stem.name,
                                   stemFault, &stemMeta, &stemMetaFailed, advance); r.failed())
            {
                if (stemMetaFailed)
                {
                    out.metadataReports.push_back (std::move (stemMeta));
                    out.metadataVerificationFailed = true;
                }
                out.result = core::Result::failure ("The mix was saved, but a stem failed: " + r.message());
                return out;
            }
            out.files.push_back (file);
            out.metadataReports.push_back (std::move (stemMeta));
        }
        return out;
    }

    const std::vector<ReleaseTarget>& releaseTargets()
    {
        // Spotify publishes -14 LUFS with true peak under -1 dBTP; Apple Music plays at about -16 LUFS.
        static const std::vector<ReleaseTarget> list {
            { "Streaming (-14 LUFS)", -14.0f, -1.0f },
            { "Apple Music (-16 LUFS)", -16.0f, -1.0f },
            { "Loud master (-9 LUFS)", -9.0f, -1.0f },
        };
        return list;
    }

    std::vector<std::string> releaseCheck (const LoudnessReport& r, const ReleaseTarget& t)
    {
        std::vector<std::string> out;
        auto num = [] (float v) { return juce::String (v, 1).toStdString(); };

        if (r.integratedLufs <= -69.0f)
        {
            out.push_back ("The export is silent or almost silent.");
            return out;
        }
        if (r.clippedSamples > 0)
            out.push_back ("Clipping: " + std::to_string (r.clippedSamples) + " samples reach full scale. Lower the master or add a limiter.");
        if (r.truePeakDbtp > t.maxTruePeak + 0.05f)
            out.push_back ("True peak " + num (r.truePeakDbtp) + " dBTP is above " + num (t.maxTruePeak)
                           + " dBTP. Lossy encoding (MP3, AAC, Ogg) may distort it.");
        const auto diff = r.integratedLufs - t.lufs;
        if (diff > 1.0f)
            out.push_back ("Loudness " + num (r.integratedLufs) + " LUFS is " + num (diff) + " LU louder than " + num (t.lufs)
                           + " LUFS. Services that normalize will turn it down, so the extra loudness buys nothing.");
        else if (diff < -1.0f)
            out.push_back ("Loudness " + num (r.integratedLufs) + " LUFS is " + num (-diff) + " LU quieter than " + num (t.lufs)
                           + " LUFS. Some services turn quiet songs up only as far as the peaks allow.");
        if (r.heldByCeiling)
            out.push_back (r.masterLimiter
                               ? "Normalizing stopped at the peak ceiling before reaching the target. Export normalizing only adds gain, it does not limit: "
                                 "raise the master limiter's input gain instead, then export without normalizing."
                               : "Normalizing stopped at the peak ceiling before reaching the target. A limiter on the master would let it get louder.");
        if (out.empty())
            out.push_back ("Ready: " + num (r.integratedLufs) + " LUFS, true peak " + num (r.truePeakDbtp) + " dBTP, no clipping.");
        return out;
    }

    juce::File findLame()
    {
        const juce::String exe =
           #if JUCE_WINDOWS
            "lame.exe";
           #else
            "lame";
           #endif
        juce::StringArray dirs;
        dirs.addTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}),
                       #if JUCE_WINDOWS
                        ";",
                       #else
                        ":",
                       #endif
                        "");
       #if JUCE_MAC
        dirs.addArray ({ "/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin" });
       #elif JUCE_WINDOWS
        dirs.add (juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("LAME").getFullPathName());
       #else
        dirs.addArray ({ "/usr/bin", "/usr/local/bin" });
       #endif
        for (const auto& d : dirs)
        {
            if (d.trim().isEmpty() || ! juce::File::isAbsolutePath (d.trim()))
                continue;   // never run a relative-path program
            const auto f = juce::File (d.trim()).getChildFile (exe);
            if (f.existsAsFile())
                return f;
        }
        return {};
    }

    // Tags (ADR-0058, FIX-02) -----------------------------------------------------------------
    AudioTags songTags (const model::SongInfo& raw)
    {
        using F = model::SongField;
        AudioTags tags;
        const auto info = model::sanitised (raw);
        if (info.empty())
            return tags;

        // Song title and Author are text values — never drop a real song titled "None".
        auto addLiteral = [&tags] (const char* name, const std::string& value)
        {
            if (! value.empty())
                tags.emplace_back (name, value);
        };
        auto addRole = [&tags] (const char* name, const std::string& value)
        {
            if (! value.empty() && ! model::isNobody (value))
                tags.emplace_back (name, value);
        };
        addLiteral ("TITLE", info[F::title]);
        // Stage name is displayed as Artist in all players when set; falls back to Author (ADR-0202).
        addLiteral ("ARTIST", model::displayArtist (info));
        if (! info[F::genre].empty()) tags.emplace_back ("GENRE", info[F::genre]);
        if (! info[F::url].empty()) tags.emplace_back ("URL", info[F::url]);
        if (! info[F::trackNumber].empty()) tags.emplace_back ("TRACKNUMBER", info[F::trackNumber]);
        if (! info[F::discNumber].empty()) tags.emplace_back ("DISCNUMBER", info[F::discNumber]);
        if (const auto aid = model::trackDiscAlbumId (info); ! aid.empty())
            tags.emplace_back ("ALBUMID", aid);
        addRole ("DATE", info[F::dateRecorded]);
        addRole ("KEY", info[F::key]);
        if (const auto& r = info[F::released]; ! r.empty())
            addRole ("RELEASETYPE", juce::String (r).toLowerCase().toStdString());
        addRole ("COMPOSER", info[F::songwriter]);
        addRole ("PUBLISHER", info[F::songwriter]);
        addRole ("LYRICIST", info[F::lyrics]);
        addRole ("PRODUCER", info[F::produced]);
        addRole ("MIXER", info[F::mixed]);
        addRole ("ENGINEER", info[F::recordingEngineer]);
        for (const auto f : { F::vocal, F::backgroundVocals, F::acousticGuitar, F::electricGuitar, F::keyboard })
            if (const auto& who = info[f]; ! who.empty() && ! model::isNobody (who))
                tags.emplace_back ("PERFORMER", who + " (" + juce::String (model::songFieldSpec (f).label).toLowerCase().toStdString() + ")");
        addRole ("COMMENT", model::songCredits (info));
        if (tags.empty())
            return tags;
        tags.emplace_back ("ENCODER", "Music Studio");
        return tags;
    }

    std::string bpmTagText (double bpm)
    {
        if (! std::isfinite (bpm) || bpm <= 0.0)
            return {};
        return std::to_string (static_cast<long long> (std::llround (bpm)));   // half away from zero
    }

    ExportTagContext exportTagContext (const model::Project& song)
    {
        ExportTagContext c;
        c.startBpm = song.bpm;   // tempo points all sit after beat 0, so this is the starting tempo
        c.lyrics = song.lyricsSheet.text;   // the saved sheet (ADR-0203), line breaks kept
        return c;
    }

    AudioTags songTags (const model::SongInfo& raw, const ExportTagContext& context)
    {
        using F = model::SongField;
        auto tags = songTags (raw);
        if (tags.empty())
            return tags;   // untagged-export policy: no Song Info, no tags at all (ADR-0058)
        const auto info = model::sanitised (raw);
        AudioTags extra;
        if (const auto album = model::albumTag (info); ! album.empty())
            extra.emplace_back ("ALBUM", album);
        if (const auto& stage = info[F::stageName]; ! stage.empty())
            extra.emplace_back ("ALBUMARTIST", stage);   // Author stays ARTIST; stage name never invents itself
        if (context.startBpm)
            if (const auto bpm = bpmTagText (*context.startBpm); ! bpm.empty())
                extra.emplace_back ("BPM", bpm);
        if (! context.lyrics.empty())
            extra.emplace_back ("LYRICS", context.lyrics);
        // Insert before ENCODER, which stays last.
        auto at = tags.end();
        if (! tags.empty() && tags.back().first == "ENCODER")
            at = std::prev (tags.end());
        tags.insert (at, extra.begin(), extra.end());
        return tags;
    }

    namespace
    {
        constexpr std::uint8_t flacStreamInfo = 0, flacVorbisComment = 4;

        struct FlacBlock
        {
            std::uint8_t type = 0;
            juce::MemoryBlock data;
        };

        /** Reads the metadata blocks after "fLaC". False when the file is not FLAC. The stream
            is left at the first audio frame. */
        bool readFlacBlocks (juce::InputStream& in, std::vector<FlacBlock>& blocks)
        {
            char magic[4] {};
            if (in.read (magic, 4) != 4 || std::memcmp (magic, "fLaC", 4) != 0)
                return false;
            for (bool last = false; ! last;)
            {
                std::uint8_t header[4] {};
                if (in.read (header, 4) != 4)
                    return false;
                last = (header[0] & 0x80) != 0;
                const auto length = (static_cast<size_t> (header[1]) << 16) | (static_cast<size_t> (header[2]) << 8) | header[3];
                FlacBlock b;
                b.type = static_cast<std::uint8_t> (header[0] & 0x7f);
                if (length > 0 && in.readIntoMemoryBlock (b.data, static_cast<juce::pointer_sized_int> (length)) != length)
                    return false;
                blocks.push_back (std::move (b));
            }
            return ! blocks.empty() && blocks.front().type == flacStreamInfo;
        }

        void putLittle32 (juce::MemoryOutputStream& out, std::uint32_t v) { out.writeInt (static_cast<int> (v)); }   // JUCE streams are little-endian

        /** Expands canonical AudioTags to Vorbis Comments (FLAC & Ogg): splits N/M track and disc
            numbers into TRACKNUMBER/TRACKTOTAL and DISCNUMBER/DISCTOTAL, and adds WEBSITE next to URL. */
        AudioTags vorbisTagsFor (const AudioTags& tags, bool includeLyrics)
        {
            AudioTags out;
            out.reserve (tags.size() + 4);
            for (const auto& [name, value] : tags)
            {
                if (value.empty() || (! includeLyrics && name == "LYRICS"))
                    continue;
                if (name == "TRACKNUMBER")
                {
                    const auto [num, tot] = model::parseTrackOrDiscNumber (value);
                    if (num > 0)
                    {
                        out.emplace_back ("TRACKNUMBER", std::to_string (num));
                        if (tot > 0)
                            out.emplace_back ("TRACKTOTAL", std::to_string (tot));
                    }
                    else
                    {
                        out.emplace_back (name, value);
                    }
                    continue;
                }
                if (name == "DISCNUMBER")
                {
                    const auto [num, tot] = model::parseTrackOrDiscNumber (value);
                    if (num > 0)
                    {
                        out.emplace_back ("DISCNUMBER", std::to_string (num));
                        if (tot > 0)
                            out.emplace_back ("DISCTOTAL", std::to_string (tot));
                    }
                    else
                    {
                        out.emplace_back (name, value);
                    }
                    continue;
                }
                out.emplace_back (name, value);
                if (name == "URL")
                    out.emplace_back ("WEBSITE", value);
            }
            return out;
        }
    }

    core::Result writeFlacTags (const juce::File& file, const AudioTags& tags)
    {
        auto in = file.createInputStream();
        std::vector<FlacBlock> blocks;
        if (in == nullptr || ! readFlacBlocks (*in, blocks))
            return core::Result::failure ("Could not read the FLAC file to tag it.");

        const auto vtags = vorbisTagsFor (tags, true);
        juce::MemoryOutputStream comment;
        const std::string vendor = "Music Studio";
        putLittle32 (comment, static_cast<std::uint32_t> (vendor.size()));
        comment.write (vendor.data(), vendor.size());
        putLittle32 (comment, static_cast<std::uint32_t> (vtags.size()));
        for (const auto& [name, value] : vtags)
        {
            const auto entry = name + "=" + value;
            putLittle32 (comment, static_cast<std::uint32_t> (entry.size()));
            comment.write (entry.data(), entry.size());
        }
        if (comment.getDataSize() >= (1u << 24))
            return core::Result::failure ("The song info is too long for a FLAC tag.");

        // STREAMINFO first (required), then the new comment, then the other blocks minus any old comment.
        std::vector<FlacBlock> out;
        out.push_back (blocks.front());
        out.push_back ({ flacVorbisComment, comment.getMemoryBlock() });
        for (size_t i = 1; i < blocks.size(); ++i)
            if (blocks[i].type != flacVorbisComment)
                out.push_back (blocks[i]);

        juce::TemporaryFile temp (file);
        {
            auto os = temp.getFile().createOutputStream();
            if (os == nullptr)
                return core::Result::failure ("Could not write the FLAC tags.");
            os->write ("fLaC", 4);
            for (size_t i = 0; i < out.size(); ++i)
            {
                const auto size = out[i].data.getSize();
                const std::uint8_t header[4] { static_cast<std::uint8_t> ((i + 1 == out.size() ? 0x80 : 0) | out[i].type),
                                               static_cast<std::uint8_t> ((size >> 16) & 0xff), static_cast<std::uint8_t> ((size >> 8) & 0xff),
                                               static_cast<std::uint8_t> (size & 0xff) };
                os->write (header, 4);
                os->write (out[i].data.getData(), size);
            }
            const auto rest = in->getTotalLength() - in->getPosition();
            const auto copied = os->writeFromInputStream (*in, rest);
            os->flush();
            if (copied != rest || os->getStatus().failed())
                return core::Result::failure ("Could not write the FLAC tags (is the disk full?).");
        }
        in.reset();
        if (! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Could not replace " + file.getFullPathName().toStdString());
        return core::Result::success();
    }

    AudioTags readFlacTags (const juce::File& file)
    {
        AudioTags tags;
        auto in = file.createInputStream();
        std::vector<FlacBlock> blocks;
        if (in == nullptr || ! readFlacBlocks (*in, blocks))
            return tags;
        for (const auto& b : blocks)
        {
            if (b.type != flacVorbisComment)
                continue;
            juce::MemoryInputStream c (b.data, false);
            auto skip = static_cast<juce::int64> (static_cast<std::uint32_t> (c.readInt()));
            c.skipNextBytes (skip);
            const auto count = static_cast<std::uint32_t> (c.readInt());
            for (std::uint32_t i = 0; i < count && ! c.isExhausted(); ++i)
            {
                const auto length = static_cast<size_t> (static_cast<std::uint32_t> (c.readInt()));
                if (length > static_cast<size_t> (c.getNumBytesRemaining()))
                    break;
                std::string entry (length, '\0');
                c.read (entry.data(), static_cast<int> (length));
                if (const auto eq = entry.find ('='); eq != std::string::npos)
                    tags.emplace_back (entry.substr (0, eq), entry.substr (eq + 1));
            }
        }
        return tags;
    }

    juce::String formatWindowsCommandLine (const juce::StringArray& args)
    {
        juce::String out;
        for (int i = 0; i < args.size(); ++i)
        {
            if (i > 0)
                out << ' ';
            const auto& arg = args[i];
            if (arg.isNotEmpty() && ! arg.containsAnyOf (" \t\n\v\""))
            {
                out << arg;
                continue;
            }
            out << '"';
            int backslashes = 0;
            for (auto ptr = arg.getCharPointer(); ! ptr.isEmpty(); ++ptr)
            {
                const auto ch = *ptr;
                if (ch == '\\')
                {
                    ++backslashes;
                }
                else if (ch == '"')
                {
                    // Double all preceding backslashes, then escape the double quote itself.
                    for (int b = 0; b < backslashes * 2 + 1; ++b)
                        out << '\\';
                    out << '"';
                    backslashes = 0;
                }
                else
                {
                    for (int b = 0; b < backslashes; ++b)
                        out << '\\';
                    backslashes = 0;
                    out << juce::String::charToString (ch);
                }
            }
            // Double trailing backslashes so they do not escape the closing quote.
            for (int b = 0; b < backslashes * 2; ++b)
                out << '\\';
            out << '"';
        }
        return out;
    }

    juce::StringArray lameTagArguments (const AudioTags& tags)
    {
        juce::StringArray args;
        if (tags.empty())
            return args;
        args.addArray ({ "--add-id3v2", "--id3v2-utf16" });   // UTF-16 keeps Unicode names intact
        juce::StringArray performers;
        for (const auto& [name, value] : tags)
        {
            const auto v = u (value);
            if (name == "TITLE")            args.addArray ({ "--tt", v });
            else if (name == "ARTIST")      args.addArray ({ "--ta", v });
            else if (name == "DATE")        args.addArray ({ "--ty", v.substring (0, 4), "--tv", "TRDA=" + v });
            else if (name == "KEY")
            {
                // ID3 TKEY holds at most three characters ("Dm", "F#"): a modal key is written as its
                // tonic with m for a minor third (ADR-0074); the full name goes in TXXX:KEY.
                auto tkey = v;
                if (const auto k = model::scale::parseSongKey (value); k && k->mode != model::scale::Mode::major && k->mode != model::scale::Mode::minor)
                {
                    tkey = juce::String (model::scale::songKeyText ({ k->tonic, model::scale::hasMinorThird (k->mode) ? model::scale::Mode::minor : model::scale::Mode::major }));
                    args.addArray ({ "--tv", "TXXX=KEY=" + v });
                }
                args.addArray ({ "--tv", "TKEY=" + tkey });
            }
            else if (name == "COMPOSER")    args.addArray ({ "--tv", "TCOM=" + v });
            else if (name == "PUBLISHER")   args.addArray ({ "--tv", "TPUB=" + v });
            else if (name == "LYRICIST")    args.addArray ({ "--tv", "TEXT=" + v });
            else if (name == "COMMENT")     args.addArray ({ "--tc", v });
            else if (name == "ENCODER")     args.addArray ({ "--tv", "TSSE=" + v });
            else if (name == "PERFORMER")   performers.add (v);
            else if (name == "ALBUM")       args.addArray ({ "--tl", v });
            else if (name == "ALBUMARTIST") args.addArray ({ "--tv", "TPE2=" + v });
            else if (name == "TRACKNUMBER") args.addArray ({ "--tn", v });
            else if (name == "DISCNUMBER")  args.addArray ({ "--tv", "TPOS=" + v });
            else if (name == "BPM")         args.addArray ({ "--tv", "TBPM=" + v });
            else if (name == "LYRICS" || name == "GENRE" || name == "URL") continue;   // added after encoding (appendMp3Id3Frames)
            else                            args.addArray ({ "--tv", "TXXX=" + u (name) + "=" + v });   // ALBUMID, RELEASETYPE, PRODUCER, MIXER, ENGINEER
        }
        if (! performers.isEmpty())
            args.addArray ({ "--tv", "TXXX=PERFORMER=" + performers.joinIntoString ("; ") });
        return args;
    }

    // ------------------------------------------------------------------------- Independent container tag readers & verifier (FIX-02)
    namespace
    {
        std::uint32_t readLE32 (const std::uint8_t* p) noexcept
        {
            return static_cast<std::uint32_t> (p[0])
                 | (static_cast<std::uint32_t> (p[1]) << 8)
                 | (static_cast<std::uint32_t> (p[2]) << 16)
                 | (static_cast<std::uint32_t> (p[3]) << 24);
        }

        std::uint32_t readBE32 (const std::uint8_t* p) noexcept
        {
            return (static_cast<std::uint32_t> (p[0]) << 24)
                 | (static_cast<std::uint32_t> (p[1]) << 16)
                 | (static_cast<std::uint32_t> (p[2]) << 8)
                 | static_cast<std::uint32_t> (p[3]);
        }

        std::uint32_t readSyncSafe32 (const std::uint8_t* p) noexcept
        {
            return ((static_cast<std::uint32_t> (p[0]) & 0x7fu) << 21)
                 | ((static_cast<std::uint32_t> (p[1]) & 0x7fu) << 14)
                 | ((static_cast<std::uint32_t> (p[2]) & 0x7fu) << 7)
                 | (static_cast<std::uint32_t> (p[3]) & 0x7fu);
        }

        std::string trimNulls (std::string s)
        {
            while (! s.empty() && s.back() == '\0')
                s.pop_back();
            return s;
        }

        std::string upperAscii (std::string s)
        {
            for (auto& c : s)
                if (c >= 'a' && c <= 'z')
                    c = static_cast<char> (c - 'a' + 'A');
            return s;
        }

        std::string normalizeNewlines (const std::string& s)
        {
            std::string out;
            out.reserve (s.size());
            for (size_t i = 0; i < s.size(); ++i)
            {
                if (s[i] == '\r')
                {
                    if (i + 1 < s.size() && s[i + 1] == '\n')
                        continue;
                    out.push_back ('\n');
                }
                else
                {
                    out.push_back (s[i]);
                }
            }
            return out;
        }

        ReadFileTagsResult readFlacVorbisTags (const juce::File& file)
        {
            ReadFileTagsResult out;
            auto in = file.createInputStream();
            std::vector<FlacBlock> blocks;
            if (in == nullptr || ! readFlacBlocks (*in, blocks))
            {
                out.error = "Not a valid FLAC container.";
                return out;
            }
            out.detectedFormat = ExportFormat::flac;
            int commentBlockCount = 0;
            for (const auto& b : blocks)
            {
                if (b.type != flacVorbisComment)
                    continue;
                ++commentBlockCount;
                if (commentBlockCount > 1)
                {
                    out.error = "Duplicate VORBIS_COMMENT blocks found in FLAC.";
                    return out;
                }
                juce::MemoryInputStream c (b.data, false);
                if (c.getNumBytesRemaining() < 8)
                {
                    out.error = "Malformed FLAC VORBIS_COMMENT header.";
                    return out;
                }
                const auto vendorLen = static_cast<juce::int64> (static_cast<std::uint32_t> (c.readInt()));
                if (vendorLen < 0 || vendorLen > c.getNumBytesRemaining() - 4)
                {
                    out.error = "Malformed FLAC VORBIS_COMMENT vendor length.";
                    return out;
                }
                c.skipNextBytes (vendorLen);
                const auto count = static_cast<std::uint32_t> (c.readInt());
                for (std::uint32_t i = 0; i < count && ! c.isExhausted(); ++i)
                {
                    if (c.getNumBytesRemaining() < 4)
                    {
                        out.error = "Truncated FLAC VORBIS_COMMENT entry.";
                        return out;
                    }
                    const auto length = static_cast<size_t> (static_cast<std::uint32_t> (c.readInt()));
                    if (length > static_cast<size_t> (c.getNumBytesRemaining()))
                    {
                        out.error = "Truncated FLAC VORBIS_COMMENT entry payload.";
                        return out;
                    }
                    std::string entry (length, '\0');
                    c.read (entry.data(), static_cast<int> (length));
                    if (const auto eq = entry.find ('='); eq != std::string::npos)
                        out.tags.emplace_back (upperAscii (entry.substr (0, eq)), entry.substr (eq + 1));
                }
            }
            out.ok = true;
            return out;
        }

        ReadFileTagsResult readOggVorbisTags (const std::uint8_t* data, size_t size)
        {
            ReadFileTagsResult out;
            if (size < 27 || std::memcmp (data, "OggS", 4) != 0)
            {
                out.error = "Not a valid Ogg container.";
                return out;
            }
            out.detectedFormat = ExportFormat::ogg;

            // Reassemble Ogg packets until we find the Vorbis comment header packet ("\x03vorbis").
            std::vector<std::uint8_t> packet;
            size_t pos = 0;
            bool foundComment = false;

            while (pos + 27 <= size && ! foundComment)
            {
                if (std::memcmp (data + pos, "OggS", 4) != 0)
                    break;
                const auto numSegs = static_cast<size_t> (data[pos + 26]);
                if (pos + 27 + numSegs > size)
                    break;
                const std::uint8_t* segTable = data + pos + 27;
                size_t dataPos = pos + 27 + numSegs;
                size_t pageDataLen = 0;
                for (size_t s = 0; s < numSegs; ++s)
                    pageDataLen += segTable[s];
                if (dataPos + pageDataLen > size)
                    break;

                size_t offset = dataPos;
                for (size_t s = 0; s < numSegs; ++s)
                {
                    const size_t segLen = segTable[s];
                    packet.insert (packet.end(), data + offset, data + offset + segLen);
                    offset += segLen;
                    if (segLen < 255)
                    {
                        // Packet boundary reached.
                        if (packet.size() >= 15 && packet[0] == 0x03 && std::memcmp (packet.data() + 1, "vorbis", 6) == 0)
                        {
                            size_t p = 7;
                            const auto vendorLen = static_cast<size_t> (readLE32 (packet.data() + p));
                            p += 4;
                            if (p + vendorLen + 4 > packet.size())
                            {
                                out.error = "Malformed Ogg Vorbis comment vendor header.";
                                return out;
                            }
                            p += vendorLen;
                            const auto count = readLE32 (packet.data() + p);
                            p += 4;
                            for (std::uint32_t i = 0; i < count; ++i)
                            {
                                if (p + 4 > packet.size())
                                {
                                    out.error = "Truncated Ogg Vorbis comment count.";
                                    return out;
                                }
                                const auto len = static_cast<size_t> (readLE32 (packet.data() + p));
                                p += 4;
                                if (p + len > packet.size())
                                {
                                    out.error = "Truncated Ogg Vorbis comment entry.";
                                    return out;
                                }
                                std::string entry (reinterpret_cast<const char*> (packet.data() + p), len);
                                p += len;
                                if (const auto eq = entry.find ('='); eq != std::string::npos)
                                    out.tags.emplace_back (upperAscii (entry.substr (0, eq)), entry.substr (eq + 1));
                            }
                            foundComment = true;
                            break;
                        }
                        packet.clear();
                    }
                }
                pos = dataPos + pageDataLen;
            }

            if (! foundComment)
            {
                out.error = "Could not locate Vorbis comment header packet in Ogg stream.";
                return out;
            }
            out.ok = true;
            return out;
        }

        std::string decodeId3String (std::uint8_t encoding, const std::uint8_t* bytes, size_t len)
        {
            if (len == 0)
                return {};
            if (encoding == 0)
            {
                // ISO-8859-1 -> UTF-8
                juce::String s;
                for (size_t i = 0; i < len && bytes[i] != 0; ++i)
                    s << juce::String::charToString (static_cast<juce::juce_wchar> (bytes[i]));
                return s.toStdString();
            }
            if (encoding == 3)
            {
                // UTF-8
                size_t end = 0;
                while (end < len && bytes[end] != 0)
                    ++end;
                return std::string (reinterpret_cast<const char*> (bytes), end);
            }
            if (encoding == 1 || encoding == 2)
            {
                // UTF-16 (with BOM for encoding 1, or BE for encoding 2)
                bool littleEndian = false;
                size_t start = 0;
                if (encoding == 1 && len >= 2)
                {
                    if (bytes[0] == 0xFF && bytes[1] == 0xFE) { littleEndian = true; start = 2; }
                    else if (bytes[0] == 0xFE && bytes[1] == 0xFF) { littleEndian = false; start = 2; }
                    else { littleEndian = true; }
                }
                std::vector<juce::CharPointer_UTF16::CharType> units;
                for (size_t i = start; i + 1 < len; i += 2)
                {
                    const auto u16 = littleEndian
                        ? static_cast<std::uint16_t> (bytes[i] | (static_cast<std::uint16_t> (bytes[i + 1]) << 8))
                        : static_cast<std::uint16_t> ((static_cast<std::uint16_t> (bytes[i]) << 8) | bytes[i + 1]);
                    if (u16 == 0)
                        break;
                    units.push_back (static_cast<juce::CharPointer_UTF16::CharType> (u16));
                }
                units.push_back (0);
                return juce::String (juce::CharPointer_UTF16 (units.data())).toStdString();
            }
            return {};
        }

        size_t findId3Terminator (std::uint8_t encoding, const std::uint8_t* bytes, size_t len)
        {
            if (encoding == 1 || encoding == 2)
            {
                for (size_t i = 0; i + 1 < len; i += 2)
                    if (bytes[i] == 0 && bytes[i + 1] == 0)
                        return i;
                return len;
            }
            for (size_t i = 0; i < len; ++i)
                if (bytes[i] == 0)
                    return i;
            return len;
        }

        ReadFileTagsResult readMp3Id3v2Tags (const std::uint8_t* data, size_t size)
        {
            ReadFileTagsResult out;
            if (size < 10)
            {
                out.error = "File too small to be an MP3.";
                return out;
            }
            out.detectedFormat = ExportFormat::mp3;
            if (std::memcmp (data, "ID3", 3) != 0)
            {
                // Valid MP3 audio without ID3v2 header? Check MPEG frame sync (0xFF 0xE0).
                if (data[0] == 0xFF && (data[1] & 0xE0u) == 0xE0u)
                {
                    out.ok = true;
                    return out;
                }
                out.error = "Not a valid MP3 / ID3v2 file.";
                return out;
            }

            const std::uint8_t majorVer = data[3];
            if (majorVer != 3 && majorVer != 4)
            {
                out.error = "Unsupported ID3v2 version (v2." + std::to_string (majorVer) + ").";
                return out;
            }
            const std::uint8_t flags = data[5];
            const auto tagSize = static_cast<size_t> (readSyncSafe32 (data + 6));
            const size_t tagEnd = std::min (size, static_cast<size_t> (10) + tagSize);

            size_t pos = 10;
            if ((flags & 0x40u) != 0 && pos + 4 <= tagEnd)
            {
                // Skip extended header.
                const auto extSize = majorVer == 4 ? static_cast<size_t> (readSyncSafe32 (data + pos))
                                                   : static_cast<size_t> (readBE32 (data + pos)) + 4;
                pos = std::min (tagEnd, pos + extSize);
            }

            while (pos + 10 <= tagEnd)
            {
                if (data[pos] == 0)
                    break; // Padding
                const std::string frameId (reinterpret_cast<const char*> (data + pos), 4);
                const auto frameSize = majorVer == 4 ? static_cast<size_t> (readSyncSafe32 (data + pos + 4))
                                                     : static_cast<size_t> (readBE32 (data + pos + 4));
                pos += 10;
                if (frameSize == 0 || frameSize > tagEnd - pos)
                    break;

                const std::uint8_t* payload = data + pos;
                if (frameId == "WXXX" && frameSize > 2 && payload[0] == 0 && payload[1] == 0)
                    out.tags.emplace_back ("WXXX", std::string (reinterpret_cast<const char*> (payload + 2), frameSize - 2));
                else if (frameId[0] == 'W' && frameId != "WXXX" && frameSize > 0)
                {
                    size_t end = frameSize;
                    while (end > 0 && payload[end - 1] == 0)
                        --end;
                    out.tags.emplace_back (frameId, std::string (reinterpret_cast<const char*> (payload), end));
                }
                else if (frameId == "TXXX" && frameSize >= 2)
                {
                    const auto enc = payload[0];
                    const size_t term = findId3Terminator (enc, payload + 1, frameSize - 1);
                    const auto desc = decodeId3String (enc, payload + 1, term);
                    const size_t termBytes = (enc == 1 || enc == 2) ? 2 : 1;
                    const size_t valStart = 1 + term + termBytes;
                    const auto val = valStart < frameSize
                        ? decodeId3String (enc, payload + valStart, frameSize - valStart)
                        : std::string();
                    out.tags.emplace_back ("TXXX:" + upperAscii (desc), val);
                }
                else if (frameId == "COMM" && frameSize >= 5)
                {
                    const auto enc = payload[0];
                    // bytes 1..3 = 3-char language code, followed by short content descriptor + terminator + actual comment
                    const size_t descStart = 4;
                    const size_t term = findId3Terminator (enc, payload + descStart, frameSize - descStart);
                    const size_t termBytes = (enc == 1 || enc == 2) ? 2 : 1;
                    const size_t valStart = descStart + term + termBytes;
                    const auto val = valStart < frameSize
                        ? decodeId3String (enc, payload + valStart, frameSize - valStart)
                        : std::string();
                    out.tags.emplace_back ("COMM", val);
                }
                else if (frameId == "USLT" && frameSize >= 5)
                {
                    const auto enc = payload[0];
                    const size_t descStart = 4;
                    const size_t term = findId3Terminator (enc, payload + descStart, frameSize - descStart);
                    const size_t termBytes = (enc == 1 || enc == 2) ? 2 : 1;
                    const size_t valStart = descStart + term + termBytes;
                    out.tags.emplace_back ("USLT", valStart < frameSize
                        ? decodeId3String (enc, payload + valStart, frameSize - valStart) : std::string());
                }
                else if (frameId[0] == 'T' && frameSize >= 2)
                {
                    const auto enc = payload[0];
                    out.tags.emplace_back (frameId, decodeId3String (enc, payload + 1, frameSize - 1));
                }
                pos += frameSize;
            }
            out.ok = true;
            return out;
        }
    }

    // ------------------------------------------------------------------------- Embedded ID3, Ogg comments (ADR-0202)
    namespace
    {
        void putBE32 (juce::MemoryOutputStream& out, std::uint32_t v)
        {
            const std::uint8_t b[4] { static_cast<std::uint8_t> (v >> 24), static_cast<std::uint8_t> (v >> 16),
                                      static_cast<std::uint8_t> (v >> 8), static_cast<std::uint8_t> (v) };
            out.write (b, 4);
        }

        void putSyncSafe (std::uint8_t* p, std::uint32_t v)
        {
            p[0] = static_cast<std::uint8_t> ((v >> 21) & 0x7f);
            p[1] = static_cast<std::uint8_t> ((v >> 14) & 0x7f);
            p[2] = static_cast<std::uint8_t> ((v >> 7) & 0x7f);
            p[3] = static_cast<std::uint8_t> (v & 0x7f);
        }

        std::uint32_t syncSafe (const std::uint8_t* p) noexcept
        {
            return (static_cast<std::uint32_t> (p[0] & 0x7f) << 21) | (static_cast<std::uint32_t> (p[1] & 0x7f) << 14)
                 | (static_cast<std::uint32_t> (p[2] & 0x7f) << 7) | static_cast<std::uint32_t> (p[3] & 0x7f);
        }

        /** UTF-16LE with a BOM: ID3v2.3 text encoding 1, which Windows reads for every script. */
        void putUtf16 (juce::MemoryOutputStream& out, const std::string& utf8, bool terminate)
        {
            out.writeByte (static_cast<char> (0xff));
            out.writeByte (static_cast<char> (0xfe));
            const auto text = juce::String::fromUTF8 (utf8.c_str());
            const auto units = text.toUTF16();
            for (auto* p = units.getAddress(); *p != 0; ++p)
                out.writeShort (static_cast<short> (*p));   // JUCE streams write little-endian
            if (terminate)
                out.writeShort (0);
        }

        void putFrame (juce::MemoryOutputStream& out, const char* id, const juce::MemoryBlock& body, int version)
        {
            out.write (id, 4);
            if (version == 4)
            {
                std::uint8_t sz[4];
                putSyncSafe (sz, static_cast<std::uint32_t> (body.getSize()));
                out.write (sz, 4);
            }
            else
            {
                putBE32 (out, static_cast<std::uint32_t> (body.getSize()));
            }
            out.writeShort (0);
            out.write (body.getData(), body.getSize());
        }

        std::string id3Url (const std::string& value)
        {
            std::string uri;
            for (const auto ch : value)
            {
                const auto c = static_cast<unsigned char> (ch);
                if (c > 32 && c < 127)
                    uri.push_back (ch);
                else
                {
                    constexpr char hex[] = "0123456789ABCDEF";
                    uri.push_back ('%');
                    uri.push_back (hex[c >> 4]);
                    uri.push_back (hex[c & 15]);
                }
            }
            return uri;
        }

        juce::MemoryBlock textFrameBody (const std::string& value)
        {
            juce::MemoryOutputStream b;
            b.writeByte (1);
            putUtf16 (b, value, false);
            return b.getMemoryBlock();
        }

        std::string toLf (const std::string& value)
        {
            std::string lf;
            lf.reserve (value.size());
            for (size_t i = 0; i < value.size(); ++i)
                if (value[i] != '\r')
                    lf.push_back (value[i]);
                else if (i + 1 >= value.size() || value[i + 1] != '\n')
                    lf.push_back ('\n');
            return lf;
        }

        juce::MemoryBlock lyricsFrameBody (const std::string& value)
        {
            juce::MemoryOutputStream b;
            b.writeByte (1);
            b.write ("XXX", 3);              // language not known
            putUtf16 (b, {}, true);          // empty content descriptor
            putUtf16 (b, toLf (value), false);
            return b.getMemoryBlock();
        }

        juce::MemoryBlock txxxFrameBody (const std::string& desc, const std::string& value)
        {
            juce::MemoryOutputStream b;
            b.writeByte (1);
            putUtf16 (b, desc, true);
            putUtf16 (b, value, false);
            return b.getMemoryBlock();
        }

        juce::MemoryBlock commFrameBody (const std::string& value)
        {
            juce::MemoryOutputStream b;
            b.writeByte (1);
            b.write ("eng", 3);
            putUtf16 (b, {}, true);
            putUtf16 (b, toLf (value), false);
            return b.getMemoryBlock();
        }

        juce::MemoryBlock framesFor (const AudioTags& tags, bool withLyrics, int version, bool fullId3 = false)
        {
            juce::MemoryOutputStream frames;
            juce::StringArray performers;
            for (const auto& [name, value] : tags)
            {
                if (value.empty())
                    continue;
                const char* id = nullptr;
                if (name == "TITLE")            id = "TIT2";
                else if (name == "ARTIST")      id = "TPE1";
                else if (name == "ALBUMARTIST") id = "TPE2";
                else if (name == "ALBUM")       id = "TALB";
                else if (name == "BPM")         id = "TBPM";
                else if (name == "COMPOSER")    id = "TCOM";
                else if (name == "PUBLISHER")   id = "TPUB";
                else if (name == "LYRICIST")    id = "TEXT";
                else if (name == "TRACKNUMBER") id = "TRCK";
                else if (name == "DISCNUMBER")  id = "TPOS";
                else if (name == "GENRE")       id = "TCON";
                else if (name == "PRODUCER")
                {
                    putFrame (frames, "TXXX", txxxFrameBody ("PRODUCER", value), version);
                    continue;
                }
                else if (name == "ALBUMID")
                {
                    putFrame (frames, "TXXX", txxxFrameBody ("ALBUMID", value), version);
                    continue;
                }
                else if (name == "URL")
                {
                    // WOAR (Official artist/performer URL) populates Windows Explorer System.Media.AuthorUrl;
                    // WXXX (User-defined URL) preserves compatibility with ID3 taggers.
                    const auto uri = id3Url (value);
                    {
                        juce::MemoryOutputStream woar;
                        woar.write (uri.data(), uri.size());
                        putFrame (frames, "WOAR", woar.getMemoryBlock(), version);
                    }
                    {
                        juce::MemoryOutputStream wxxx;
                        wxxx.writeByte (0);
                        wxxx.writeByte (0);
                        wxxx.write (uri.data(), uri.size());
                        putFrame (frames, "WXXX", wxxx.getMemoryBlock(), version);
                    }
                    continue;
                }
                else if (name == "LYRICS" && withLyrics)
                {
                    putFrame (frames, "USLT", lyricsFrameBody (value), version);
                    continue;
                }
                else if (fullId3)
                {
                    if (name == "DATE")
                    {
                        if (value.size() >= 4)
                            putFrame (frames, "TYER", textFrameBody (value.substr (0, 4)), version);
                        id = "TRDA";
                    }
                    else if (name == "KEY")
                    {
                        auto tkey = value;
                        if (const auto k = model::scale::parseSongKey (value); k && k->mode != model::scale::Mode::major && k->mode != model::scale::Mode::minor)
                        {
                            tkey = model::scale::songKeyText ({ k->tonic, model::scale::hasMinorThird (k->mode) ? model::scale::Mode::minor : model::scale::Mode::major });
                            putFrame (frames, "TXXX", txxxFrameBody ("KEY", value), version);
                        }
                        putFrame (frames, "TKEY", textFrameBody (tkey), version);
                        continue;
                    }
                    else if (name == "COMMENT")
                    {
                        putFrame (frames, "COMM", commFrameBody (value), version);
                        continue;
                    }
                    else if (name == "ENCODER")     id = "TSSE";
                    else if (name == "PERFORMER")   { performers.add (u (value)); continue; }
                    else if (name == "RELEASETYPE" || name == "MIXER" || name == "ENGINEER")
                    {
                        putFrame (frames, "TXXX", txxxFrameBody (name, value), version);
                        continue;
                    }
                }
                if (id != nullptr)
                    putFrame (frames, id, textFrameBody (value), version);
            }
            if (fullId3 && ! performers.isEmpty())
                putFrame (frames, "TXXX", txxxFrameBody ("PERFORMER", performers.joinIntoString ("; ").toStdString()), version);
            return frames.getMemoryBlock();
        }

        juce::MemoryBlock id3TagFrom (const juce::MemoryBlock& frames)
        {
            juce::MemoryOutputStream tag;
            std::uint8_t header[10] { 'I', 'D', '3', 3, 0, 0, 0, 0, 0, 0 };
            putSyncSafe (header + 6, static_cast<std::uint32_t> (frames.getSize()));
            tag.write (header, 10);
            tag.write (frames.getData(), frames.getSize());
            return tag.getMemoryBlock();
        }

        // Ogg page checksum: CRC-32, polynomial 0x04c11db7, not reflected, initial value 0.
        std::uint32_t oggCrc (const std::uint8_t* data, size_t size)
        {
            static const auto table = []
            {
                std::array<std::uint32_t, 256> t {};
                for (std::uint32_t i = 0; i < 256; ++i)
                {
                    auto r = i << 24;
                    for (int k = 0; k < 8; ++k)
                        r = (r & 0x80000000u) != 0 ? (r << 1) ^ 0x04c11db7u : (r << 1);
                    t[i] = r;
                }
                return t;
            }();
            std::uint32_t crc = 0;
            for (size_t i = 0; i < size; ++i)
                crc = (crc << 8) ^ table[((crc >> 24) ^ data[i]) & 0xffu];
            return crc;
        }

        struct OggPage
        {
            size_t offset = 0, headerSize = 0, bodySize = 0;
            std::vector<std::uint8_t> lacing;
        };

        bool parseOggPages (const std::uint8_t* d, size_t size, std::vector<OggPage>& pages)
        {
            size_t pos = 0;
            while (pos < size)
            {
                if (pos + 27 > size || std::memcmp (d + pos, "OggS", 4) != 0)
                    return false;
                OggPage p;
                p.offset = pos;
                const size_t segs = d[pos + 26];
                if (pos + 27 + segs > size)
                    return false;
                p.lacing.assign (d + pos + 27, d + pos + 27 + segs);
                p.headerSize = 27 + segs;
                for (auto l : p.lacing)
                    p.bodySize += l;
                if (pos + p.headerSize + p.bodySize > size)
                    return false;
                pos += p.headerSize + p.bodySize;
                pages.push_back (std::move (p));
            }
            return ! pages.empty();
        }

        void writeLE32At (std::uint8_t* p, std::uint32_t v) noexcept
        {
            p[0] = static_cast<std::uint8_t> (v);
            p[1] = static_cast<std::uint8_t> (v >> 8);
            p[2] = static_cast<std::uint8_t> (v >> 16);
            p[3] = static_cast<std::uint8_t> (v >> 24);
        }

        core::Result replaceFileWith (const juce::File& file, const void* data, size_t size, const char* what)
        {
            juce::TemporaryFile temp (file);
            if (! temp.getFile().replaceWithData (data, size))
                return core::Result::failure (std::string ("Could not write the ") + what + " (is the disk full?).");
            if (! temp.overwriteTargetFileWithTemporary())
                return core::Result::failure ("Could not replace " + file.getFullPathName().toStdString());
            return core::Result::success();
        }
    }

    juce::MemoryBlock buildWavId3Tag (const AudioTags& tags)
    {
        const auto frames = framesFor (tags, false, 3);
        if (frames.getSize() == 0)
            return {};
        return id3TagFrom (frames);
    }

    core::Result writeWavId3Chunk (const juce::File& file, const AudioTags& tags, bool* skipped)
    {
        if (skipped != nullptr)
            *skipped = false;
        const auto tag = buildWavId3Tag (tags);
        if (tag.getSize() == 0)
            return core::Result::success();

        struct Span { juce::int64 offset, size; };
        std::vector<Span> keep;
        {
            auto in = file.createInputStream();
            if (in == nullptr)
                return core::Result::failure ("Could not open the WAV file to add its ID3 tag.");
            const auto fileSize = in->getTotalLength();
            char hdr[12] {};
            if (fileSize < 12 || in->read (hdr, 12) != 12 || std::memcmp (hdr, "RIFF", 4) != 0
                || std::memcmp (hdr + 8, "WAVE", 4) != 0)
            {
                if (skipped != nullptr)
                    *skipped = true;   // RF64 or not RIFF: left exactly as written, INFO only
                return core::Result::success();
            }
            juce::int64 pos = 12;
            while (pos + 8 <= fileSize)
            {
                in->setPosition (pos);
                std::uint8_t ch[8] {};
                if (in->read (ch, 8) != 8)
                    break;
                const auto payload = static_cast<juce::int64> (readLE32 (ch + 4));
                auto span = 8 + payload + (payload & 1);
                if (pos + span > fileSize)
                    span = fileSize - pos;
                const bool isId3 = std::memcmp (ch, "id3 ", 4) == 0 || std::memcmp (ch, "ID3 ", 4) == 0;
                if (! isId3)
                    keep.push_back ({ pos, span });
                pos += span;
            }
        }

        juce::int64 body = 4;
        for (const auto& k : keep)
            body += k.size + (k.size & 1);
        const auto tagChunk = 8 + static_cast<juce::int64> (tag.getSize() + (tag.getSize() & 1));
        if (body + tagChunk > static_cast<juce::int64> (0xFFFFFFF0LL))
        {
            if (skipped != nullptr)
                *skipped = true;
            return core::Result::success();
        }

        juce::TemporaryFile temp (file);
        {
            auto in = file.createInputStream();
            auto out = temp.getFile().createOutputStream();
            if (in == nullptr || out == nullptr)
                return core::Result::failure ("Could not rewrite the WAV file for its ID3 tag.");
            out->write ("RIFF", 4);
            out->writeInt (static_cast<int> (static_cast<std::uint32_t> (body + tagChunk)));
            out->write ("WAVE", 4);
            std::vector<char> buf (1 << 16);
            for (const auto& k : keep)
            {
                in->setPosition (k.offset);
                auto remaining = k.size;
                while (remaining > 0)
                {
                    const auto want = static_cast<int> (std::min<juce::int64> (remaining, static_cast<juce::int64> (buf.size())));
                    if (in->read (buf.data(), want) != want || ! out->write (buf.data(), static_cast<size_t> (want)))
                        return core::Result::failure ("Could not copy the WAV audio while adding its ID3 tag.");
                    remaining -= want;
                }
                if ((k.size & 1) != 0)
                    out->writeByte (0);
            }
            out->write ("id3 ", 4);
            out->writeInt (static_cast<int> (tag.getSize()));
            out->write (tag.getData(), tag.getSize());
            if ((tag.getSize() & 1) != 0)
                out->writeByte (0);
            out->flush();
            if (out->getStatus().failed())
                return core::Result::failure ("Could not write the WAV ID3 tag (is the disk full?).");
        }
        if (! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Could not replace " + file.getFullPathName().toStdString());
        return core::Result::success();
    }

    core::Result writeAiffId3Chunk (const juce::File& file, const AudioTags& tags)
    {
        const auto frames = framesFor (tags, true, 3, /*fullId3*/ true);
        if (frames.getSize() == 0)
            return core::Result::success();
        const auto tag = id3TagFrom (frames);

        struct Span { juce::int64 offset, size; };
        std::vector<Span> keep;
        char formType[4] { 'A', 'I', 'F', 'F' };
        {
            auto in = file.createInputStream();
            if (in == nullptr)
                return core::Result::failure ("Could not open the AIFF file to add its ID3 tag.");
            const auto fileSize = in->getTotalLength();
            char hdr[12] {};
            if (fileSize < 12 || in->read (hdr, 12) != 12 || std::memcmp (hdr, "FORM", 4) != 0
                || (std::memcmp (hdr + 8, "AIFF", 4) != 0 && std::memcmp (hdr + 8, "AIFC", 4) != 0))
                return core::Result::failure ("Not a valid AIFF file.");
            std::memcpy (formType, hdr + 8, 4);
            juce::int64 pos = 12;
            while (pos + 8 <= fileSize)
            {
                in->setPosition (pos);
                std::uint8_t ch[8] {};
                if (in->read (ch, 8) != 8)
                    break;
                const auto payload = static_cast<juce::int64> (readBE32 (ch + 4));
                auto span = 8 + payload + (payload & 1);
                if (pos + span > fileSize)
                    span = fileSize - pos;
                const bool isId3 = std::memcmp (ch, "ID3 ", 4) == 0 || std::memcmp (ch, "id3 ", 4) == 0;
                if (! isId3)
                    keep.push_back ({ pos, span });
                pos += span;
            }
        }

        juce::int64 body = 4;
        for (const auto& k : keep)
            body += k.size + (k.size & 1);
        const auto tagChunk = 8 + static_cast<juce::int64> (tag.getSize() + (tag.getSize() & 1));
        if (body + tagChunk > static_cast<juce::int64> (0xFFFFFFF0LL))
            return core::Result::failure ("AIFF file exceeds 4 GB IFF size limit.");

        juce::TemporaryFile temp (file);
        {
            auto in = file.createInputStream();
            auto out = temp.getFile().createOutputStream();
            if (in == nullptr || out == nullptr)
                return core::Result::failure ("Could not rewrite the AIFF file for its ID3 tag.");
            out->write ("FORM", 4);
            out->writeIntBigEndian (static_cast<int> (static_cast<std::uint32_t> (body + tagChunk)));
            out->write (formType, 4);
            std::vector<char> buf (1 << 16);
            for (const auto& k : keep)
            {
                in->setPosition (k.offset);
                auto remaining = k.size;
                while (remaining > 0)
                {
                    const auto want = static_cast<int> (std::min<juce::int64> (remaining, static_cast<juce::int64> (buf.size())));
                    if (in->read (buf.data(), want) != want || ! out->write (buf.data(), static_cast<size_t> (want)))
                        return core::Result::failure ("Could not copy the AIFF audio while adding its ID3 tag.");
                    remaining -= want;
                }
                if ((k.size & 1) != 0)
                    out->writeByte (0);
            }
            out->write ("ID3 ", 4);
            out->writeIntBigEndian (static_cast<int> (static_cast<std::uint32_t> (tag.getSize())));
            out->write (tag.getData(), tag.getSize());
            if ((tag.getSize() & 1) != 0)
                out->writeByte (0);
            out->flush();
            if (out->getStatus().failed())
                return core::Result::failure ("Could not write the AIFF ID3 tag (is the disk full?).");
        }
        if (! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Could not replace " + file.getFullPathName().toStdString());
        return core::Result::success();
    }

    core::Result writeOggComments (const juce::File& file, const AudioTags& tags)
    {
        juce::MemoryBlock bytes;
        if (! file.loadFileAsData (bytes) || bytes.getSize() < 27)
            return core::Result::failure ("Could not read the Ogg file to tag it.");
        const auto* d = static_cast<const std::uint8_t*> (bytes.getData());
        std::vector<OggPage> pages;
        if (! parseOggPages (d, bytes.getSize(), pages))
            return core::Result::failure ("The Ogg file is not valid, so it was not tagged.");
        if (pages[0].lacing.size() != 1)
            return core::Result::failure ("Unexpected Ogg identification page; the file was not re-tagged.");

        // The comment and setup packets follow the identification page and end on a page boundary.
        std::vector<std::vector<std::uint8_t>> packets (1);
        size_t headerPages = 1;
        for (size_t pi = 1; pi < pages.size() && packets.size() < 3; ++pi)
        {
            const auto& p = pages[pi];
            size_t at = p.offset + p.headerSize;
            for (size_t si = 0; si < p.lacing.size(); ++si)
            {
                if (packets.size() >= 3)
                    return core::Result::failure ("The Ogg headers share a page with audio; the file was not re-tagged.");
                packets.back().insert (packets.back().end(), d + at, d + at + p.lacing[si]);
                at += p.lacing[si];
                if (p.lacing[si] < 255)
                    packets.emplace_back();
            }
            headerPages = pi + 1;
        }
        if (packets.size() != 3 || ! packets[2].empty() || packets[0].size() < 11 || packets[0][0] != 3
            || std::memcmp (packets[0].data() + 1, "vorbis", 6) != 0 || packets[1].empty() || packets[1][0] != 5)
            return core::Result::failure ("Could not find the Vorbis comment and setup headers.");

        const auto& oldComment = packets[0];
        const auto vendorLen = static_cast<size_t> (readLE32 (oldComment.data() + 7));
        if (11 + vendorLen > oldComment.size())
            return core::Result::failure ("Malformed Vorbis comment vendor.");
        juce::MemoryOutputStream comment;
        comment.writeByte (3);
        comment.write ("vorbis", 6);
        comment.write (oldComment.data() + 7, 4 + vendorLen);
        // Ogg has no lyric requirement (ADR-0203): the sheet goes to MP3/AIFF USLT and FLAC LYRICS.
        const auto vtags = vorbisTagsFor (tags, false);
        putLittle32 (comment, static_cast<std::uint32_t> (vtags.size()));
        for (const auto& [name, value] : vtags)
        {
            const auto entry = name + "=" + value;
            putLittle32 (comment, static_cast<std::uint32_t> (entry.size()));
            comment.write (entry.data(), entry.size());
        }
        comment.writeByte (1);
        const auto& setup = packets[1];

        const auto serial = readLE32 (d + pages[0].offset + 14);
        juce::MemoryOutputStream out;
        out.write (d + pages[0].offset, pages[0].headerSize + pages[0].bodySize);   // identification page as is

        std::vector<std::uint8_t> payload (static_cast<const std::uint8_t*> (comment.getData()),
                                           static_cast<const std::uint8_t*> (comment.getData()) + comment.getDataSize());
        payload.insert (payload.end(), setup.begin(), setup.end());
        std::vector<std::uint8_t> laces;
        auto lace = [&laces] (size_t n)
        {
            while (n >= 255) { laces.push_back (255); n -= 255; }
            laces.push_back (static_cast<std::uint8_t> (n));
        };
        lace (comment.getDataSize());
        lace (setup.size());

        std::uint32_t sequence = 1;
        size_t segAt = 0, bodyAt = 0;
        bool continued = false;
        while (segAt < laces.size())
        {
            const auto n = std::min<size_t> (255, laces.size() - segAt);
            size_t bodySize = 0;
            bool finishesPacket = false;
            for (size_t i = 0; i < n; ++i)
            {
                bodySize += laces[segAt + i];
                if (laces[segAt + i] < 255)
                    finishesPacket = true;
            }
            std::vector<std::uint8_t> page (27 + n + bodySize, 0);
            std::memcpy (page.data(), "OggS", 4);
            page[5] = continued ? 1 : 0;
            if (! finishesPacket)
                std::memset (page.data() + 6, 0xff, 8);   // RFC 3533: granule -1 when no packet completes on this page
            writeLE32At (page.data() + 14, serial);
            writeLE32At (page.data() + 18, sequence++);
            page[26] = static_cast<std::uint8_t> (n);
            std::memcpy (page.data() + 27, laces.data() + segAt, n);
            std::memcpy (page.data() + 27 + n, payload.data() + bodyAt, bodySize);
            writeLE32At (page.data() + 22, oggCrc (page.data(), page.size()));
            out.write (page.data(), page.size());
            continued = laces[segAt + n - 1] == 255;
            segAt += n;
            bodyAt += bodySize;
        }

        for (size_t pi = headerPages; pi < pages.size(); ++pi)
        {
            const auto& p = pages[pi];
            std::vector<std::uint8_t> page (d + p.offset, d + p.offset + p.headerSize + p.bodySize);
            writeLE32At (page.data() + 18, sequence++);
            writeLE32At (page.data() + 22, 0);
            writeLE32At (page.data() + 22, oggCrc (page.data(), page.size()));
            out.write (page.data(), page.size());
        }
        return replaceFileWith (file, out.getData(), out.getDataSize(), "Ogg tags");
    }

    core::Result appendMp3Id3Frames (const juce::File& file, const AudioTags& tags)
    {
        AudioTags wanted;
        for (const auto& t : tags)
            if ((t.first == "LYRICS" || t.first == "URL" || t.first == "GENRE") && ! t.second.empty())
                wanted.push_back (t);
        if (wanted.empty())
            return core::Result::success();

        juce::MemoryBlock bytes;
        if (! file.loadFileAsData (bytes) || bytes.getSize() < 10)
            return core::Result::failure ("Could not read the MP3 to add its lyrics.");
        const auto* d = static_cast<const std::uint8_t*> (bytes.getData());
        juce::MemoryOutputStream out;
        if (std::memcmp (d, "ID3", 3) == 0 && (d[3] == 3 || d[3] == 4) && (d[5] & 0xc0) == 0)
        {
            const int version = d[3];
            const auto tagSize = static_cast<size_t> (syncSafe (d + 6));
            if (10 + tagSize > bytes.getSize())
                return core::Result::failure ("The MP3 ID3 tag is truncated.");
            size_t end = 10;
            while (end + 10 <= 10 + tagSize && d[end] != 0)
            {
                const auto fs = version == 4 ? static_cast<size_t> (syncSafe (d + end + 4)) : static_cast<size_t> (readBE32 (d + end + 4));
                if (end + 10 + fs > 10 + tagSize)
                    break;
                end += 10 + fs;
            }
            const auto extra = framesFor (wanted, true, version);
            std::uint8_t header[10];
            std::memcpy (header, d, 10);
            putSyncSafe (header + 6, static_cast<std::uint32_t> ((end - 10) + extra.getSize()));
            out.write (header, 10);
            out.write (d + 10, end - 10);
            out.write (extra.getData(), extra.getSize());
            out.write (d + 10 + tagSize, bytes.getSize() - 10 - tagSize);   // audio frames unchanged
        }
        else
        {
            const auto tag = id3TagFrom (framesFor (wanted, true, 3));
            out.write (tag.getData(), tag.getSize());
            out.write (d, bytes.getSize());
        }
        return replaceFileWith (file, out.getData(), out.getDataSize(), "MP3 lyrics");
    }

    ReadFileTagsResult readExportedFileTags (const juce::File& file, std::optional<ExportFormat> expectedFormat)
    {
        ReadFileTagsResult out;
        if (! file.existsAsFile())
        {
            out.error = "Exported file does not exist on disk.";
            return out;
        }
        juce::MemoryBlock bytes;
        // Read up to 16 MB for tag inspection (headers/tags sit at the start or end; for WAV/Ogg/FLAC/MP3
        // small test/real exports or streamed chunks work cleanly; for huge WAVs with trailing LIST/INFO
        // we parse via InputStream if > 16 MB).
        const auto totalLen = file.getSize();
        if (totalLen < 4)
        {
            out.error = "Exported file is empty or truncated.";
            return out;
        }

        // Detect container by content magic bytes (never relying solely on extension).
        std::uint8_t magic[12] {};
        {
            auto in = file.createInputStream();
            if (in == nullptr || in->read (magic, static_cast<int> (std::min<juce::int64> (12, totalLen))) < 4)
            {
                out.error = "Could not open exported file for tag verification.";
                return out;
            }
        }

        std::optional<ExportFormat> detected;
        if (totalLen >= 12 && std::memcmp (magic, "RIFF", 4) == 0 && std::memcmp (magic + 8, "WAVE", 4) == 0)
            detected = ExportFormat::wav;
        else if (totalLen >= 12 && std::memcmp (magic, "FORM", 4) == 0
                 && (std::memcmp (magic + 8, "AIFF", 4) == 0 || std::memcmp (magic + 8, "AIFC", 4) == 0))
            detected = ExportFormat::aiff;
        else if (std::memcmp (magic, "fLaC", 4) == 0)
            detected = ExportFormat::flac;
        else if (std::memcmp (magic, "OggS", 4) == 0)
            detected = ExportFormat::ogg;
        else if (std::memcmp (magic, "ID3", 3) == 0 || (magic[0] == 0xFF && (magic[1] & 0xE0u) == 0xE0u))
            detected = ExportFormat::mp3;

        if (! detected.has_value())
        {
            out.error = "Unrecognized audio container header.";
            return out;
        }
        if (expectedFormat.has_value() && *detected != *expectedFormat)
        {
            out.error = "Container header does not match expected export format.";
            return out;
        }

        if (*detected == ExportFormat::flac)
            return readFlacVorbisTags (file);

        if (*detected == ExportFormat::aiff)
        {
            auto in = file.createInputStream();
            if (in == nullptr)
            {
                out.error = "Could not reopen AIFF file.";
                return out;
            }
            out.detectedFormat = ExportFormat::aiff;
            in->setPosition (12);
            while (! in->isExhausted() && in->getPosition() + 8 <= totalLen)
            {
                std::uint8_t hdr[8] {};
                if (in->read (hdr, 8) != 8)
                    break;
                const std::string id (reinterpret_cast<const char*> (hdr), 4);
                const auto chunkSize = static_cast<juce::int64> (readBE32 (hdr + 4));
                const auto chunkStart = in->getPosition();
                if (chunkSize < 0 || chunkStart + chunkSize > totalLen)
                {
                    out.error = "Truncated AIFF IFF chunk (" + id + ").";
                    return out;
                }
                if ((id == "ID3 " || id == "id3 ") && chunkSize >= 10 && chunkSize <= 4 * 1024 * 1024)
                {
                    juce::MemoryBlock id3Data;
                    if (in->readIntoMemoryBlock (id3Data, static_cast<juce::pointer_sized_int> (chunkSize)) == static_cast<size_t> (chunkSize))
                    {
                        const auto id3 = readMp3Id3v2Tags (static_cast<const std::uint8_t*> (id3Data.getData()), id3Data.getSize());
                        for (const auto& [k, v] : id3.tags)
                            out.tags.emplace_back (k, v);
                    }
                }
                in->setPosition (chunkStart + chunkSize + (chunkSize & 1));
            }
            out.ok = true;
            return out;
        }

        if (*detected == ExportFormat::wav)
        {
            // Stream-walk RIFF chunks so multi-GB WAV masters never allocate large buffers.
            auto in = file.createInputStream();
            if (in == nullptr)
            {
                out.error = "Could not reopen WAV file.";
                return out;
            }
            out.detectedFormat = ExportFormat::wav;
            in->setPosition (12);
            while (! in->isExhausted() && in->getPosition() + 8 <= totalLen)
            {
                std::uint8_t hdr[8] {};
                if (in->read (hdr, 8) != 8)
                    break;
                const std::string id (reinterpret_cast<const char*> (hdr), 4);
                const auto chunkSize = static_cast<juce::int64> (readLE32 (hdr + 4));
                const auto chunkStart = in->getPosition();
                if (chunkSize < 0 || chunkStart + chunkSize > totalLen)
                {
                    out.error = "Truncated WAV RIFF chunk (" + id + ").";
                    return out;
                }
                if (id == "LIST" && chunkSize >= 4 && chunkSize <= 4 * 1024 * 1024)
                {
                    juce::MemoryBlock listData;
                    if (in->readIntoMemoryBlock (listData, static_cast<juce::pointer_sized_int> (chunkSize)) == static_cast<size_t> (chunkSize)
                        && std::memcmp (listData.getData(), "INFO", 4) == 0)
                    {
                        const auto* p = static_cast<const std::uint8_t*> (listData.getData());
                        size_t sub = 4;
                        const size_t listEnd = listData.getSize();
                        while (sub + 8 <= listEnd)
                        {
                            const std::string subId (reinterpret_cast<const char*> (p + sub), 4);
                            const auto subSize = static_cast<size_t> (readLE32 (p + sub + 4));
                            sub += 8;
                            if (subSize > listEnd - sub)
                            {
                                out.error = "Truncated WAV LIST/INFO subchunk (" + subId + ").";
                                return out;
                            }
                            std::string val (reinterpret_cast<const char*> (p + sub), subSize);
                            if (subId == "INAM" || subId == "IPRD" || subId == "IART")
                            {
                                // Skip whole UTF-8 sequences so a continuation byte is never converted.
                                for (size_t i = 0; i < val.size();)
                                {
                                    const auto c = static_cast<unsigned char> (val[i]);
                                    if (c == 0x92) { val.replace (i, 1, "\xe2\x80\x99"); i += 3; }
                                    else i += c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
                                }
                            }
                            out.tags.emplace_back (upperAscii (subId), trimNulls (std::move (val)));
                            sub += subSize + (subSize & 1u);
                        }
                    }
                }
                else if ((id == "id3 " || id == "ID3 ") && chunkSize >= 10 && chunkSize <= 4 * 1024 * 1024)
                {
                    juce::MemoryBlock id3Data;
                    if (in->readIntoMemoryBlock (id3Data, static_cast<juce::pointer_sized_int> (chunkSize)) == static_cast<size_t> (chunkSize))
                    {
                        const auto id3 = readMp3Id3v2Tags (static_cast<const std::uint8_t*> (id3Data.getData()), id3Data.getSize());
                        for (const auto& [k, v] : id3.tags)
                            out.tags.emplace_back ("ID3:" + k, v);
                    }
                }
                in->setPosition (chunkStart + chunkSize + (chunkSize & 1));
            }
            out.ok = true;
            return out;
        }

        // Ogg Vorbis comment header and MP3 ID3v2 header both live at the very start of the file (<= 2 MB).
        auto in = file.createInputStream();
        if (in == nullptr)
        {
            out.error = "Could not open file for metadata inspection.";
            return out;
        }
        const auto readBytes = static_cast<juce::pointer_sized_int> (std::min<juce::int64> (totalLen, 2 * 1024 * 1024));
        if (in->readIntoMemoryBlock (bytes, readBytes) == 0)
        {
            out.error = "Could not read metadata header bytes.";
            return out;
        }

        const auto* ptr = static_cast<const std::uint8_t*> (bytes.getData());
        if (*detected == ExportFormat::ogg)
            return readOggVorbisTags (ptr, bytes.getSize());
        return readMp3Id3v2Tags (ptr, bytes.getSize());
    }

    std::string FileMetadataReport::summaryText() const
    {
        switch (status)
        {
            case MetadataVerificationStatus::verified:                    return "Metadata verified";
            case MetadataVerificationStatus::verifiedWithCommentFallback: return "Some credits stored in Comments";
            case MetadataVerificationStatus::incomplete:                  return "Metadata incomplete";
            case MetadataVerificationStatus::unverified:                  return "Metadata unverified";
            case MetadataVerificationStatus::noSongInfo:                  return "No Song Info supplied";
        }
        return "Metadata unverified";
    }

    std::string FileMetadataReport::detailedText() const
    {
        std::string out = (outputLabel.empty() ? file.getFileName().toStdString() : outputLabel + " (" + file.getFileName().toStdString() + ")")
                        + " - " + summaryText() + "\n";
        if (! readError.empty())
            out += "  Read error: " + readError + "\n";
        if (! dedicatedTagsRead.empty())
        {
            out += "  Dedicated tags verified: ";
            for (size_t i = 0; i < dedicatedTagsRead.size(); ++i)
                out += (i > 0 ? ", " : "") + dedicatedTagsRead[i];
            out += "\n";
        }
        if (! creditsInComments.empty())
        {
            out += "  Credits preserved in Comments: ";
            for (size_t i = 0; i < creditsInComments.size(); ++i)
                out += (i > 0 ? ", " : "") + creditsInComments[i];
            out += "\n";
        }
        for (const auto& f : fields)
        {
            if (! f.matched)
            {
                out += "  MISMATCH " + f.fieldName + " [" + f.targetTag + "]: expected \"" + f.expectedValue
                    + "\", got \"" + (f.actualValue.empty() ? "<missing>" : f.actualValue) + "\"\n";
            }
        }
        return out;
    }

    MetadataVerificationStatus ExportResult::overallMetadataStatus() const noexcept
    {
        if (metadataReports.empty())
            return MetadataVerificationStatus::noSongInfo;
        bool anyUnverified = false;
        bool anyIncomplete = false;
        bool anyCommentFallback = false;
        bool anyVerified = false;
        for (const auto& r : metadataReports)
        {
            switch (r.status)
            {
                case MetadataVerificationStatus::unverified:                  anyUnverified = true; break;
                case MetadataVerificationStatus::incomplete:                  anyIncomplete = true; break;
                case MetadataVerificationStatus::verifiedWithCommentFallback: anyCommentFallback = true; break;
                case MetadataVerificationStatus::verified:                    anyVerified = true; break;
                case MetadataVerificationStatus::noSongInfo:                  break;
            }
        }
        if (anyIncomplete)      return MetadataVerificationStatus::incomplete;
        if (anyUnverified)      return MetadataVerificationStatus::unverified;
        if (anyCommentFallback) return MetadataVerificationStatus::verifiedWithCommentFallback;
        if (anyVerified)        return MetadataVerificationStatus::verified;
        return MetadataVerificationStatus::noSongInfo;
    }

    FileMetadataReport verifyExportedFileMetadata (const juce::File& file,
                                                   ExportFormat format,
                                                   const model::SongInfo& expectedRaw,
                                                   const std::string& outputLabel,
                                                   const ExportTagContext& context)
    {
        using F = model::SongField;
        FileMetadataReport rep;
        rep.file = file;
        rep.format = format;
        rep.outputLabel = outputLabel;

        const auto info = model::sanitised (expectedRaw);
        const auto expectedTags = songTags (info);
        if (expectedTags.empty())
        {
            rep.status = MetadataVerificationStatus::noSongInfo;
            return rep;
        }

        const auto read = readExportedFileTags (file, format);
        if (! read.ok)
        {
            rep.status = MetadataVerificationStatus::unverified;
            rep.readError = read.error;
            return rep;
        }

        auto findFirst = [&read] (const std::string& key) -> std::string
        {
            const auto up = upperAscii (key);
            for (const auto& [k, v] : read.tags)
                if (upperAscii (k) == up)
                    return v;
            return {};
        };
        auto findAll = [&read] (const std::string& key) -> std::vector<std::string>
        {
            std::vector<std::string> vals;
            const auto up = upperAscii (key);
            for (const auto& [k, v] : read.tags)
                if (upperAscii (k) == up)
                    vals.push_back (v);
            return vals;
        };

        const std::string commentText = [&]
        {
            switch (format)
            {
                case ExportFormat::wav:  return normalizeNewlines (findFirst ("ICMT"));
                case ExportFormat::flac: return normalizeNewlines (findFirst ("COMMENT"));
                case ExportFormat::ogg:  return normalizeNewlines (findFirst ("COMMENT"));
                case ExportFormat::mp3:  return normalizeNewlines (findFirst ("COMM"));
                case ExportFormat::aiff: return normalizeNewlines (findFirst ("COMM"));
            }
            return std::string();
        }();

        auto checkDedicated = [&] (const std::string& fieldName, const std::string& expected,
                                   const std::string& tagKey, bool critical)
        {
            if (expected.empty())
                return;
            MetadataFieldCheck c;
            c.fieldName = fieldName;
            c.expectedValue = expected;
            c.targetTag = tagKey;
            c.actualValue = normalizeNewlines (findFirst (tagKey));
            c.matched = (c.actualValue == normalizeNewlines (expected));
            c.critical = critical;
            if (c.matched)
                rep.dedicatedTagsRead.push_back (fieldName + " (" + tagKey + ")");
            else
            {
                rep.missingOrMismatched.push_back (fieldName);
                if (critical)
                    rep.criticalMismatch = true;
            }
            rep.fields.push_back (std::move (c));
        };

        auto checkInComments = [&] (const std::string& fieldName, const std::string& labelPrefix, const std::string& expected)
        {
            if (expected.empty())
                return;
            const std::string needle = labelPrefix + ": " + expected;
            MetadataFieldCheck c;
            c.fieldName = fieldName;
            c.expectedValue = expected;
            c.targetTag = "COMMENT";
            c.viaCommentFallback = true;
            c.matched = commentText.find (needle) != std::string::npos;
            c.actualValue = c.matched ? expected : std::string();
            if (c.matched)
                rep.creditsInComments.push_back (fieldName);
            else
                rep.missingOrMismatched.push_back (fieldName);
            rep.fields.push_back (std::move (c));
        };

        const auto& title = info[F::title];
        const auto artist = model::displayArtist (info);
        const auto& date = info[F::dateRecorded];
        const auto& key = info[F::key];
        const auto& released = info[F::released];
        const auto roleOrEmpty = [&info] (F f) -> std::string
        {
            const auto& v = info[f];
            return (! v.empty() && ! model::isNobody (v)) ? v : std::string();
        };
        const auto composer = roleOrEmpty (F::songwriter);
        const auto publisher = composer;
        const auto lyricist = roleOrEmpty (F::lyrics);
        const auto producer = roleOrEmpty (F::produced);
        const auto beat = roleOrEmpty (F::beat);
        const auto mixed = roleOrEmpty (F::mixed);
        const auto mastered = roleOrEmpty (F::mastered);
        const auto engineer = roleOrEmpty (F::recordingEngineer);
        // ADR-0202 additions: written by this app for every format, never critical.
        const auto album = model::albumTag (info);
        const auto& stageName = info[F::stageName];
        const auto& trackNum = info[F::trackNumber];
        const auto& discNum = info[F::discNumber];
        const auto albumId = model::trackDiscAlbumId (info);
        const bool id3 = format == ExportFormat::wav || format == ExportFormat::mp3 || format == ExportFormat::aiff;
        const std::string prefix = format == ExportFormat::wav ? "ID3:" : "";
        checkDedicated ("Genre", info[F::genre], id3 ? prefix + "TCON" : "GENRE", false);
        checkDedicated ("URL", id3 ? id3Url (info[F::url]) : info[F::url], id3 ? prefix + "WXXX" : "URL", false);
        if (id3)
            checkDedicated ("Author URL", id3Url (info[F::url]), prefix + "WOAR", false);
        else
            checkDedicated ("Website", info[F::url], "WEBSITE", false);
        checkDedicated ("Publisher", publisher, id3 ? prefix + "TPUB" : "PUBLISHER", false);
        if (id3)
        {
            checkDedicated ("Track number", trackNum, prefix + "TRCK", false);
            checkDedicated ("Disc number", discNum, prefix + "TPOS", false);
            checkDedicated ("Album ID", albumId, prefix + "TXXX:ALBUMID", false);
        }
        else
        {
            const auto [trN, trT] = model::parseTrackOrDiscNumber (trackNum);
            const auto [dsN, dsT] = model::parseTrackOrDiscNumber (discNum);
            if (trN > 0) checkDedicated ("Track number", std::to_string (trN), "TRACKNUMBER", false);
            if (trT > 0) checkDedicated ("Track total",  std::to_string (trT), "TRACKTOTAL", false);
            if (dsN > 0) checkDedicated ("Disc number",  std::to_string (dsN), "DISCNUMBER", false);
            if (dsT > 0) checkDedicated ("Disc total",   std::to_string (dsT), "DISCTOTAL", false);
            checkDedicated ("Album ID", albumId, "ALBUMID", false);
        }
        const auto bpm = context.startBpm ? bpmTagText (*context.startBpm) : std::string();
        const auto& lyricsSheet = context.lyrics;

        if (format == ExportFormat::wav)
        {
            checkDedicated ("Song title", title, "INAM", true);
            checkDedicated ("Artist", artist, "IART", true);
            checkDedicated ("Date recorded", date, "ICRD", false);
            checkDedicated ("Songwriter / composer", composer, "IMUS", false);
            checkDedicated ("Publisher (INFO)", publisher, "IPUB", false);
            checkDedicated ("URL (INFO)", info[F::url], "IURL", false);
            checkDedicated ("Track number (INFO)", trackNum, "ITRK", false);
            checkDedicated ("Lyrics", lyricist, "IWRI", false);
            checkDedicated ("Produced", producer, "IPRO", false);
            checkDedicated ("Recording engineer", engineer, "IENG", false);
            checkDedicated ("Album", album, "IPRD", false);
            checkDedicated ("Song title (ID3)", title, "ID3:TIT2", false);
            checkDedicated ("Artist (ID3)", artist, "ID3:TPE1", false);
            checkDedicated ("Album (ID3)", album, "ID3:TALB", false);
            checkDedicated ("Album artist (ID3)", stageName, "ID3:TPE2", false);
            checkDedicated ("BPM (ID3)", bpm, "ID3:TBPM", false);
            checkInComments ("Key", "Key", key);
            checkInComments ("Released", "Released", released);
            checkInComments ("Beat", "Beat", beat);
            checkInComments ("Mixed", "Mixed", mixed);
            checkInComments ("Mastered", "Mastered", mastered);
            for (const auto pf : { F::vocal, F::backgroundVocals, F::acousticGuitar, F::electricGuitar, F::keyboard })
                checkInComments (model::songFieldSpec (pf).label, model::songFieldSpec (pf).label, roleOrEmpty (pf));
        }
        else if (format == ExportFormat::flac)
        {
            checkDedicated ("Song title", title, "TITLE", true);
            checkDedicated ("Artist", artist, "ARTIST", true);
            checkDedicated ("Date recorded", date, "DATE", false);
            checkDedicated ("Key", key, "KEY", false);
            if (! released.empty())
                checkDedicated ("Released", juce::String (released).toLowerCase().toStdString(), "RELEASETYPE", false);
            checkDedicated ("Songwriter / composer", composer, "COMPOSER", false);
            checkDedicated ("Lyrics", lyricist, "LYRICIST", false);
            checkDedicated ("Produced", producer, "PRODUCER", false);
            checkDedicated ("Mixed", mixed, "MIXER", false);
            checkDedicated ("Recording engineer", engineer, "ENGINEER", false);
            checkDedicated ("Album", album, "ALBUM", false);
            checkDedicated ("Album artist", stageName, "ALBUMARTIST", false);
            checkDedicated ("BPM", bpm, "BPM", false);
            checkDedicated ("Lyrics sheet", lyricsSheet, "LYRICS", false);
            checkInComments ("Beat", "Beat", beat);
            checkInComments ("Mastered", "Mastered", mastered);

            const auto performersRead = findAll ("PERFORMER");
            for (const auto pf : { F::vocal, F::backgroundVocals, F::acousticGuitar, F::electricGuitar, F::keyboard })
            {
                const auto who = roleOrEmpty (pf);
                if (who.empty())
                    continue;
                const std::string expectedPerf = who + " (" + juce::String (model::songFieldSpec (pf).label).toLowerCase().toStdString() + ")";
                MetadataFieldCheck c;
                c.fieldName = model::songFieldSpec (pf).label;
                c.expectedValue = expectedPerf;
                c.targetTag = "PERFORMER";
                c.matched = std::find (performersRead.begin(), performersRead.end(), expectedPerf) != performersRead.end();
                c.actualValue = c.matched ? expectedPerf : std::string();
                if (c.matched)
                    rep.dedicatedTagsRead.push_back (c.fieldName + " (PERFORMER)");
                else
                    rep.missingOrMismatched.push_back (c.fieldName);
                rep.fields.push_back (std::move (c));
            }
        }
        else if (format == ExportFormat::ogg)
        {
            checkDedicated ("Song title", title, "TITLE", true);
            checkDedicated ("Artist", artist, "ARTIST", true);
            checkDedicated ("Date recorded", date, "DATE", false);
            checkDedicated ("Album", album, "ALBUM", false);
            checkDedicated ("Album artist", stageName, "ALBUMARTIST", false);
            checkDedicated ("BPM", bpm, "BPM", false);
            checkInComments ("Key", "Key", key);
            checkInComments ("Released", "Released", released);
            checkInComments ("Songwriter / composer", "Songwriter / composer", composer);
            checkInComments ("Lyrics", "Lyrics", lyricist);
            checkInComments ("Produced", "Produced", producer);
            checkInComments ("Beat", "Beat", beat);
            checkInComments ("Mixed", "Mixed", mixed);
            checkInComments ("Mastered", "Mastered", mastered);
            checkInComments ("Recording engineer", "Recording engineer", engineer);
            for (const auto pf : { F::vocal, F::backgroundVocals, F::acousticGuitar, F::electricGuitar, F::keyboard })
                checkInComments (model::songFieldSpec (pf).label, model::songFieldSpec (pf).label, roleOrEmpty (pf));
        }
        else if (format == ExportFormat::mp3 || format == ExportFormat::aiff)
        {
            checkDedicated ("Song title", title, "TIT2", true);
            checkDedicated ("Artist", artist, "TPE1", true);
            checkDedicated ("Date recorded", date, "TRDA", false);
            if (! key.empty())
            {
                const auto parsedKey = model::scale::parseSongKey (key);
                const bool isModal = parsedKey && parsedKey->mode != model::scale::Mode::major && parsedKey->mode != model::scale::Mode::minor;
                if (isModal)
                {
                    checkDedicated ("Key", key, "TXXX:KEY", false);
                    const std::string shortKey = model::scale::songKeyText ({ parsedKey->tonic,
                        model::scale::hasMinorThird (parsedKey->mode) ? model::scale::Mode::minor : model::scale::Mode::major });
                    checkDedicated ("Key (ID3 TKEY)", shortKey, "TKEY", false);
                }
                else
                {
                    checkDedicated ("Key", key, "TKEY", false);
                }
            }
            if (! released.empty())
                checkDedicated ("Released", juce::String (released).toLowerCase().toStdString(), "TXXX:RELEASETYPE", false);
            checkDedicated ("Songwriter / composer", composer, "TCOM", false);
            checkDedicated ("Lyrics", lyricist, "TEXT", false);
            checkDedicated ("Produced", producer, "TXXX:PRODUCER", false);
            checkDedicated ("Mixed", mixed, "TXXX:MIXER", false);
            checkDedicated ("Recording engineer", engineer, "TXXX:ENGINEER", false);
            checkDedicated ("Album", album, "TALB", false);
            checkDedicated ("Album artist", stageName, "TPE2", false);
            checkDedicated ("BPM", bpm, "TBPM", false);
            checkDedicated ("Lyrics sheet", lyricsSheet, "USLT", false);
            checkInComments ("Beat", "Beat", beat);
            checkInComments ("Mastered", "Mastered", mastered);

            const auto perfJoined = findFirst ("TXXX:PERFORMER");
            for (const auto pf : { F::vocal, F::backgroundVocals, F::acousticGuitar, F::electricGuitar, F::keyboard })
            {
                const auto who = roleOrEmpty (pf);
                if (who.empty())
                    continue;
                const std::string expectedPerf = who + " (" + juce::String (model::songFieldSpec (pf).label).toLowerCase().toStdString() + ")";
                MetadataFieldCheck c;
                c.fieldName = model::songFieldSpec (pf).label;
                c.expectedValue = expectedPerf;
                c.targetTag = "TXXX:PERFORMER";
                c.matched = perfJoined.find (expectedPerf) != std::string::npos;
                c.actualValue = c.matched ? expectedPerf : perfJoined;
                if (c.matched)
                    rep.dedicatedTagsRead.push_back (c.fieldName + " (TXXX:PERFORMER)");
                else
                    rep.missingOrMismatched.push_back (c.fieldName);
                rep.fields.push_back (std::move (c));
            }
        }

        if (! rep.missingOrMismatched.empty())
            rep.status = MetadataVerificationStatus::incomplete;
        else if (! rep.creditsInComments.empty())
            rep.status = MetadataVerificationStatus::verifiedWithCommentFallback;
        else
            rep.status = MetadataVerificationStatus::verified;

        return rep;
    }
}
