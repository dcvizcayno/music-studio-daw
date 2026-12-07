#include "Export.h"

#include <ms/dsp/Loudness.h>
#include <ms/engine/ProjectPlayer.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <random>

namespace ms::app
{
    namespace
    {
        constexpr int block = 512;

        struct Range
        {
            double from = 0.0, to = 0.0;
            juce::int64 samples = 0;
        };

        Range rangeFor (const model::Project& song, const ExportOptions& o)
        {
            Range r;
            r.from = std::max (0.0, o.fromBeat);
            r.to = o.toBeat >= 0.0 ? o.toBeat : song.contentEndBeat();
            r.to = std::max (r.to, r.from);
            const auto seconds = (r.to - r.from) * 60.0 / std::max (1.0, song.bpm) + std::max (0.0, o.tailSeconds);
            r.samples = static_cast<juce::int64> (seconds * o.sampleRate);
            return r;
        }

        /** Plays [from, to) plus the tail through a private player, handing each block to `sink`.
            Returns false if `sink` asked to stop. */
        bool render (const model::Project& song, const Range& range, double sampleRate,
                     const std::function<bool (juce::AudioBuffer<float>&, int)>& sink)
        {
            auto copy = song;
            copy.loopEnabled = false;   // once through, then let tails ring out

            engine::ProjectPlayer player;
            player.prepare (sampleRate, block);
            player.setProject (copy);
            player.setPlayheadBeat (range.from);
            player.play();

            juce::AudioBuffer<float> buffer (2, block);
            const juce::MidiBuffer none;
            for (juce::int64 done = 0; done < range.samples; done += block)
            {
                const auto n = static_cast<int> (std::min<juce::int64> (block, range.samples - done));
                buffer.clear();
                if (player.playheadBeat() >= range.to && player.isPlaying())
                    player.stop();   // song over: notes release, tails continue
                player.process (buffer.getArrayOfWritePointers(), 2, n, none);
                if (! sink (buffer, n))
                    return false;
            }
            player.collectGarbage();
            return true;
        }

        std::unique_ptr<juce::AudioFormatWriter> makeWriter (ExportFormat format, std::unique_ptr<juce::OutputStream>& stream,
                                                             double sampleRate, int bits, int oggQuality)
        {
            auto options = juce::AudioFormatWriterOptions{}.withSampleRate (sampleRate).withNumChannels (2);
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
            auto writer = makeWriter (o.format, stream, o.sampleRate, o.format == ExportFormat::wav ? o.bitDepth : bits, o.oggQualityIndex);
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

            const auto finished = render (song, range, o.sampleRate, [&] (juce::AudioBuffer<float>& buffer, int n)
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
                const juce::StringArray args { o.lameExecutable.getFullPathName(), "--quiet", "--cbr", "-b",
                                               juce::String (std::clamp (o.mp3Kbps, 32, 320)), "-q", "2",
                                               wavFile.getFullPathName(), temp.getFile().getFullPathName() };
                if (! lame.start (args, 0) || ! lame.waitForProcessToFinish (10 * 60 * 1000) || lame.getExitCode() != 0
                    || temp.getFile().getSize() <= 0)
                    return core::Result::failure ("The LAME encoder failed to make the MP3.");
            }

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
                report->clippedSamples = clipped;
            }
            return core::Result::success();
        }

        juce::String safeName (const std::string& name)
        {
            auto s = juce::File::createLegalFileName (juce::String::fromUTF8 (name.c_str())).trim();
            return s.isEmpty() ? juce::String ("Track") : s;
        }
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

    ExportResult exportSong (const model::Project& song, const juce::File& target, const ExportOptions& o,
                             const std::function<bool (float)>& progress)
    {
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

        const auto range = rangeFor (song, o);
        if (range.samples <= 0)
        {
            out.result = core::Result::failure ("Nothing to export: the song is empty.");
            return out;
        }

        // Stems: every track with clips, played alone through the same mixer and master.
        std::vector<const model::Track*> stemTracks;
        if (o.stems)
            for (const auto& t : song.tracks)
                if (! t.clips.empty() && ! t.muted)
                    stemTracks.push_back (&t);

        const auto measurePasses = o.normalize != Normalize::off ? 1 : 0;
        const auto totalWork = static_cast<double> (range.samples) * static_cast<double> (1 + measurePasses + stemTracks.size());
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
            if (! render (song, range, o.sampleRate, [&] (juce::AudioBuffer<float>& b, int n)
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
        out.files.push_back (target);
        out.report = report;

        // Stems, with the mix's gain so they add up to it.
        const auto base = target.getFileNameWithoutExtension();
        for (const auto* track : stemTracks)
        {
            auto solo = song;
            for (auto& t : solo.tracks)
                t.solo = t.id == track->id;
            const auto file = target.getSiblingFile (base + " - " + safeName (track->name) + extensionFor (o.format));
            if (auto r = writeOne (solo, range, file, o, gainDb, nullptr, advance); r.failed())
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
            out.push_back ("Normalizing stopped at the peak ceiling before reaching the target. A limiter on the master would let it get louder.");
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
}
