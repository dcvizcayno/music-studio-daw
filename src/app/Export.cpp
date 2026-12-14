#include "Export.h"

#include <ms/dsp/Loudness.h>
#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Scales.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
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
                    else if (name == "COMMENT")  add (juce::WavAudioFormat::riffInfoComment, value);
                    else if (name == "ENCODER")  add (juce::WavAudioFormat::riffInfoSoftware, value);
                }
                else if (format == ExportFormat::ogg)
                {
                    if (name == "TITLE")         add (juce::OggVorbisAudioFormat::id3title, value);
                    else if (name == "ARTIST")   add (juce::OggVorbisAudioFormat::id3artist, value);
                    else if (name == "DATE")     add (juce::OggVorbisAudioFormat::id3date, value);
                    else if (name == "COMMENT")  add (juce::OggVorbisAudioFormat::id3comment, value);
                    else if (name == "ENCODER")  add (juce::OggVorbisAudioFormat::encoderName, value);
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
            }
            return nullptr;
        }

        int integerBits (const ExportOptions& o)
        {
            switch (o.format)
            {
                case ExportFormat::wav:  return o.bitDepth == 32 ? 0 : (o.bitDepth == 16 ? 16 : 24);
                case ExportFormat::flac: return o.bitDepth == 16 ? 16 : 24;
                case ExportFormat::mp3:  return 24;
                case ExportFormat::ogg:  return 0;   // the encoder takes floats
            }
            return 0;
        }

        /** Renders one file (the mix or a stem) with `gainDb`, measuring as it goes. */
        core::Result writeOne (const model::Project& song, const Range& range, const juce::File& target, const ExportOptions& o,
                               float gainDb, LoudnessReport* report, const std::function<bool (juce::int64)>& advance)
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
            const auto tags = songTags (song.info);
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
                if (! lame.start (args, 0) || ! lame.waitForProcessToFinish (10 * 60 * 1000) || lame.getExitCode() != 0
                    || temp.getFile().getSize() <= 0)
                    return core::Result::failure ("The LAME encoder failed to make the MP3.");
            }

            if (o.format == ExportFormat::flac && ! tags.empty())
                if (auto r = writeFlacTags (temp.getFile(), tags); r.failed())
                    return r;

            if (! temp.overwriteTargetFileWithTemporary())
                return core::Result::failure ("Could not replace " + target.getFullPathName().toStdString());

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
        }
        return ".wav";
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
            if (i.mixerChannel > 0 && i.mixerChannel < n)
                fed[static_cast<size_t> (i.mixerChannel)] = true;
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
                    if (i.mixerChannel == 0)
                        i.muted = true;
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
                             || std::any_of (stemSong.instruments.begin(), stemSong.instruments.end(), [] (const model::Instrument& i) { return i.mixerChannel == 0 && ! i.muted; })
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
        if (auto r = writeOne (song, range, target, o, gainDb, &report, advance); r.failed())
        {
            out.result = r;
            return out;
        }
        report.gainDb = gainDb;
        report.heldByCeiling = held;
        report.masterLimiter = ! song.mixer.empty()
                            && std::any_of (song.mixer[0].effects.begin(), song.mixer[0].effects.end(),
                                            [] (const model::Effect& e) { return e.type == "limiter" && ! e.bypassed; });
        out.files.push_back (target);
        out.report = report;

        // Stems, with the mix's gain so they add up to it.
        const auto project = target.getFileNameWithoutExtension();
        std::vector<juce::String> used;
        int number = 0;
        for (auto& stem : stems)
        {
            auto name = stemFileName (o.stemNames, project, ++number, stem.name, stem.kind, original.bpm);
            for (int k = 2; std::find (used.begin(), used.end(), name.toLowerCase()) != used.end() || name == project; ++k)
                name = stemFileName (o.stemNames, project, number, stem.name, stem.kind, original.bpm) + " (" + juce::String (k) + ")";
            used.push_back (name.toLowerCase());
            const auto file = target.getSiblingFile (name + extensionFor (o.format));
            auto& stemTitle = stem.song.info[model::SongField::title];
            if (! stemTitle.empty())
                stemTitle = model::cleanSongText (stemTitle + " (" + stem.name + ")");
            if (auto r = writeOne (stem.song, range, file, o, gainDb, nullptr, advance); r.failed())
            {
                out.result = core::Result::failure ("The mix was saved, but a stem failed: " + r.message());
                return out;
            }
            out.files.push_back (file);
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

    // Tags (ADR-0058) -------------------------------------------------------------------------
    AudioTags songTags (const model::SongInfo& raw)
    {
        using F = model::SongField;
        AudioTags tags;
        const auto info = model::sanitised (raw);
        if (info.empty())
            return tags;

        auto add = [&tags] (const char* name, const std::string& value)
        {
            if (! value.empty() && ! model::isNobody (value))
                tags.emplace_back (name, value);
        };
        add ("TITLE", info[F::title]);
        add ("ARTIST", info[F::author]);
        add ("DATE", info[F::dateRecorded]);
        add ("KEY", info[F::key]);
        if (const auto& r = info[F::released]; ! r.empty())
            add ("RELEASETYPE", juce::String (r).toLowerCase().toStdString());
        add ("COMPOSER", info[F::songwriter]);
        add ("LYRICIST", info[F::lyrics]);
        add ("PRODUCER", info[F::produced]);
        add ("MIXER", info[F::mixed]);
        add ("ENGINEER", info[F::recordingEngineer]);
        for (const auto f : { F::vocal, F::backgroundVocals, F::acousticGuitar, F::electricGuitar, F::keyboard })
            if (const auto& who = info[f]; ! who.empty() && ! model::isNobody (who))
                tags.emplace_back ("PERFORMER", who + " (" + juce::String (model::songFieldSpec (f).label).toLowerCase().toStdString() + ")");
        add ("COMMENT", model::songCredits (info));
        tags.emplace_back ("ENCODER", "Music Studio");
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
    }

    core::Result writeFlacTags (const juce::File& file, const AudioTags& tags)
    {
        auto in = file.createInputStream();
        std::vector<FlacBlock> blocks;
        if (in == nullptr || ! readFlacBlocks (*in, blocks))
            return core::Result::failure ("Could not read the FLAC file to tag it.");

        juce::MemoryOutputStream comment;
        const std::string vendor = "Music Studio";
        putLittle32 (comment, static_cast<std::uint32_t> (vendor.size()));
        comment.write (vendor.data(), vendor.size());
        putLittle32 (comment, static_cast<std::uint32_t> (tags.size()));
        for (const auto& [name, value] : tags)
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

    juce::StringArray lameTagArguments (const AudioTags& tags)
    {
        juce::StringArray args;
        if (tags.empty())
            return args;
        // A double quote or a trailing backslash would break the command line on Windows.
        auto safe = [] (const std::string& v)
        {
            auto s = u (v).replaceCharacter ('"', '\'');
            while (s.endsWithChar ('\\'))
                s = s.dropLastCharacters (1);
            return s;
        };
        args.addArray ({ "--add-id3v2", "--id3v2-utf16" });   // UTF-16 keeps names with accents intact
        juce::StringArray performers;
        for (const auto& [name, value] : tags)
        {
            const auto v = safe (value);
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
            else if (name == "LYRICIST")    args.addArray ({ "--tv", "TEXT=" + v });
            else if (name == "COMMENT")     args.addArray ({ "--tc", v });
            else if (name == "ENCODER")     args.addArray ({ "--tv", "TSSE=" + v });
            else if (name == "PERFORMER")   performers.add (v);
            else                            args.addArray ({ "--tv", "TXXX=" + u (name) + "=" + v });   // RELEASETYPE, PRODUCER, MIXER, ENGINEER
        }
        if (! performers.isEmpty())
            args.addArray ({ "--tv", "TXXX=PERFORMER=" + performers.joinIntoString ("; ") });
        return args;
    }
}
