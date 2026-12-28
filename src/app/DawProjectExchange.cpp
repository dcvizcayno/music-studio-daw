#include "DawProjectExchange.h"

#include <ms/dsp/Effects.h>
#include <ms/engine/ProjectPlayer.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <set>

namespace ms::app::dawproject
{
    namespace
    {
        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        bool isCancelled (const std::atomic<bool>* flag) noexcept
        {
            return flag != nullptr && flag->load (std::memory_order_relaxed);
        }

        bool isSafeArchivePath (const juce::String& raw)
        {
            if (raw.isEmpty())
                return false;
            const auto norm = raw.replaceCharacter ('\\', '/');
            if (norm.startsWithChar ('/') || norm.containsChar (':'))
                return false;
            for (int i = 0; i < norm.length(); ++i)
                if (norm[i] < 32)
                    return false;
            const auto parts = juce::StringArray::fromTokens (norm, "/", {});
            for (const auto& part : parts)
                if (part == ".." || part == ".")
                    return false;
            return true;
        }

        bool isSafeAudioExtension (const juce::String& path)
        {
            const auto lower = path.toLowerCase();
            return lower.endsWith (".wav") || lower.endsWith (".aif") || lower.endsWith (".aiff")
                || lower.endsWith (".flac") || lower.endsWith (".ogg") || lower.endsWith (".mp3");
        }

        juce::String colourToHex (std::uint32_t argb)
        {
            return juce::String::formatted ("#%06x", static_cast<unsigned int> (argb & 0x00ffffffu));
        }

        std::uint32_t hexToColour (const juce::String& hex, std::uint32_t fallback)
        {
            auto s = hex.trim();
            if (s.startsWithChar ('#'))
                s = s.substring (1);
            if (s.length() == 6)
                return 0xff000000u | static_cast<std::uint32_t> (s.getHexValue32());
            if (s.length() == 8)
                return static_cast<std::uint32_t> (s.getHexValue32());
            return fallback;
        }

        double readDoubleAttr (const juce::XmlElement& el, const char* name, double fallback)
        {
            if (! el.hasAttribute (name))
                return fallback;
            const double v = el.getDoubleAttribute (name, fallback);
            return std::isfinite (v) ? v : fallback;
        }

        std::string effectDisplayLabel (const model::Effect& fx)
        {
            if (fx.isPlugin())
            {
                const juce::File f (u (fx.pluginPath));
                return f.getFileNameWithoutExtension().isNotEmpty()
                    ? ("Plugin: " + f.getFileName().toStdString())
                    : ("Plugin: " + fx.pluginPath);
            }
            if (const auto* retired = model::retiredNativeEffectDisplayName (fx.type))
                return std::string (retired);
            if (const auto t = dsp::effectTypeFromString (fx.type))
                return std::string ("Built-in: ") + dsp::displayName (*t);
            return "Effect: " + fx.type;
        }

        double songEndBeat (const model::Project& song)
        {
            double end = 4.0;
            for (const auto& t : song.tracks)
                for (const auto& c : t.clips)
                    end = std::max (end, c.endBeat());
            return end;
        }

        /** Renders a single track's wet signal offline as a 24-bit WAV fallback stem using a private ProjectPlayer. */
        bool renderTrackFallbackWav (const model::Project& song,
                                     size_t trackIndex,
                                     const juce::File& wavOut,
                                     double sampleRate,
                                     const std::atomic<bool>* cancel)
        {
            if (trackIndex >= song.tracks.size() || isCancelled (cancel))
                return false;

            auto copy = song;
            copy.clearListeners();
            copy.loopEnabled = false;
            const int targetCh = copy.tracks[trackIndex].mixerChannel;
            for (size_t i = 0; i < copy.tracks.size(); ++i)
            {
                copy.tracks[i].solo = (i == trackIndex);
                copy.tracks[i].muted = (i != trackIndex);
            }
            for (size_t c = 1; c < copy.mixer.size(); ++c)
                copy.mixer[c].solo = (static_cast<int> (c) == targetCh);

            const double endBeat = songEndBeat (copy);
            const double totalSec = std::clamp (copy.secondsAt (endBeat) + 1.0, 0.25, 1800.0);
            const int totalFrames = static_cast<int> (std::ceil (totalSec * sampleRate));
            constexpr int blockSize = 512;

            engine::ProjectPlayer player;
            player.prepare (sampleRate, blockSize);
            player.setProject (copy);
            player.setPlayheadBeat (0.0);
            player.play();

            (void) wavOut.getParentDirectory().createDirectory();
            (void) wavOut.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> outStream = wavOut.createOutputStream();
            if (outStream == nullptr)
                return false;
            auto writer = wav.createWriterFor (
                outStream,
                juce::AudioFormatWriterOptions {}
                    .withSampleRate (sampleRate)
                    .withNumChannels (2)
                    .withBitsPerSample (24));
            if (writer == nullptr)
                return false;

            juce::AudioBuffer<float> block (2, blockSize);
            juce::MidiBuffer emptyMidi;
            int done = 0;
            while (done < totalFrames)
            {
                if (isCancelled (cancel))
                {
                    writer.reset();
                    (void) wavOut.deleteFile();
                    return false;
                }
                const int n = std::min (blockSize, totalFrames - done);
                block.clear (0, n);
                float* chans[2] { block.getWritePointer (0), block.getWritePointer (1) };
                player.process (chans, 2, n, emptyMidi);
                if (! writer->writeFromAudioSampleBuffer (block, 0, n))
                    return false;
                done += n;
            }
            return true;
        }
    }

    juce::String CompatibilityReport::toText() const
    {
        juce::StringArray lines;
        lines.add (isImport ? "DAWproject Import Compatibility Report"
                            : "DAWproject Export Compatibility Report");
        lines.add ("----------------------------------------");
        lines.add ("Tracks mapped: " + juce::String (tracksMapped)
                   + " | Audio clips: " + juce::String (audioClipsMapped)
                   + " | MIDI clips: " + juce::String (midiClipsMapped)
                   + " (" + juce::String (midiNotesMapped) + " notes)"
                   + " | Tempo points: " + juce::String (tempoChangesMapped));
        if (fallbackStemsRendered > 0)
            lines.add ("Rendered fallback stems included: " + juce::String (fallbackStemsRendered));

        if (! mappedSummary.empty())
        {
            lines.add ("");
            lines.add ("Mapped fields:");
            for (const auto& s : mappedSummary)
                lines.add ("  + " + u (s));
        }

        if (! missingMedia.empty())
        {
            lines.add ("");
            lines.add ("Missing media (" + juce::String (static_cast<int> (missingMedia.size())) + "):");
            for (const auto& m : missingMedia)
                lines.add ("  ! " + u (m));
        }

        if (! unsupportedFields.empty())
        {
            lines.add ("");
            lines.add ("Unsupported / non-portable fields (" + juce::String (static_cast<int> (unsupportedFields.size())) + "):");
            for (const auto& item : unsupportedFields)
                lines.add ("  - " + u (item));
        }
        else
        {
            lines.add ("");
            lines.add ("Unsupported fields: None.");
        }

        if (! warnings.empty())
        {
            lines.add ("");
            lines.add ("Warnings:");
            for (const auto& w : warnings)
                lines.add ("  * " + u (w));
        }
        return lines.joinIntoString ("\n");
    }

    bool hasUnsupportedDevices (const model::Project& song) noexcept
    {
        for (const auto& ch : song.mixer)
            if (! ch.effects.empty())
                return true;
        for (const auto& inst : song.instruments)
            if (inst.kind == model::InstrumentKind::plugin || inst.kind == model::InstrumentKind::synth
                || inst.kind == model::InstrumentKind::sampler || inst.kind == model::InstrumentKind::drummer)
                return true;
        return false;
    }

    core::Result exportDawProject (const model::Project& song,
                                   const juce::File& destinationFile,
                                   CompatibilityReport& report,
                                   const ExportOptions& options)
    {
        report = {};
        report.isImport = false;

        if (isCancelled (options.cancel))
        {
            report.cancelled = true;
            return core::Result::failure ("DAWproject export cancelled.");
        }

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        // Build metadata.xml
        juce::XmlElement metaXml ("MetaData");
        const auto titleText = ! song.info[model::SongField::title].empty()
            ? u (song.info[model::SongField::title])
            : destinationFile.getFileNameWithoutExtension();
        metaXml.createNewChildElement ("Title")->addTextElement (titleText);
        if (! song.info[model::SongField::author].empty())
            metaXml.createNewChildElement ("Artist")->addTextElement (u (song.info[model::SongField::author]));
        metaXml.createNewChildElement ("Comment")->addTextElement ("Exported by Mr Music Studio (DAWproject v1.0)");

        // Build project.xml
        juce::XmlElement projXml ("Project");
        projXml.setAttribute ("version", "1.0");

        auto* appEl = projXml.createNewChildElement ("Application");
        appEl->setAttribute ("name", "Mr Music Studio");
        appEl->setAttribute ("version", "0.10");

        auto* transportEl = projXml.createNewChildElement ("Transport");
        auto* tempoEl = transportEl->createNewChildElement ("Tempo");
        tempoEl->setAttribute ("id", "tempo");
        tempoEl->setAttribute ("value", song.bpm);
        tempoEl->setAttribute ("unit", "bpm");
        auto* tsEl = transportEl->createNewChildElement ("TimeSignature");
        tsEl->setAttribute ("id", "timesig");
        tsEl->setAttribute ("numerator", song.timeSigNumerator);
        tsEl->setAttribute ("denominator", song.timeSigDenominator);

        auto* structureEl = projXml.createNewChildElement ("Structure");
        auto* arrangementEl = projXml.createNewChildElement ("Arrangement");
        arrangementEl->setAttribute ("id", "arrangement");

        // Tempo map automation
        auto* tempoAutoEl = arrangementEl->createNewChildElement ("TempoAutomation");
        tempoAutoEl->setAttribute ("target", "tempo");
        {
            auto* pt0 = tempoAutoEl->createNewChildElement ("RealPoint");
            pt0->setAttribute ("time", 0.0);
            pt0->setAttribute ("value", song.bpm);
            for (const auto& tp : song.tempoPoints)
            {
                auto* pt = tempoAutoEl->createNewChildElement ("RealPoint");
                pt->setAttribute ("time", tp.beat);
                pt->setAttribute ("value", tp.bpm);
                ++report.tempoChangesMapped;
            }
        }

        auto* lanesRootEl = arrangementEl->createNewChildElement ("Lanes");
        lanesRootEl->setAttribute ("timeUnit", "beats");

        // Master channel in Structure
        if (! song.mixer.empty())
        {
            const auto& master = song.mixer[0];
            auto* masterTrack = structureEl->createNewChildElement ("Track");
            masterTrack->setAttribute ("id", "master_track");
            masterTrack->setAttribute ("name", u (master.name.empty() ? std::string ("Master") : master.name));
            masterTrack->setAttribute ("contentType", "audio");
            auto* ch = masterTrack->createNewChildElement ("Channel");
            ch->setAttribute ("id", "master_ch");
            ch->setAttribute ("role", "master");
            ch->setAttribute ("audioChannels", 2);
            ch->setAttribute ("mute", master.muted ? "true" : "false");
            auto* vol = ch->createNewChildElement ("Volume");
            vol->setAttribute ("value", static_cast<double> (master.volume));
            vol->setAttribute ("unit", "linear");
            auto* pan = ch->createNewChildElement ("Pan");
            pan->setAttribute ("value", std::clamp ((static_cast<double> (master.pan) + 1.0) * 0.5, 0.0, 1.0));
            pan->setAttribute ("unit", "normalized");
            if (! master.effects.empty())
            {
                auto* devs = ch->createNewChildElement ("Devices");
                for (const auto& fx : master.effects)
                {
                    auto* d = devs->createNewChildElement ("Device");
                    d->setAttribute ("deviceRole", "audioFX");
                    d->setAttribute ("deviceName", u (effectDisplayLabel (fx)));
                    d->setAttribute ("enabled", fx.bypassed ? "false" : "true");
                    report.unsupportedFields.push_back ("Master insert not portable via DAWproject XML: " + effectDisplayLabel (fx));
                }
            }
        }

        // Track media deduplication map: absolute path -> archive subpath "audio/..."
        std::map<std::string, juce::String> embeddedMedia;
        std::set<juce::String> takenNames;
        std::vector<std::pair<juce::File, juce::String>> filesToZip;
        std::vector<juce::File> tempFallbacksToClean;

        auto ensureMediaEntry = [&] (const std::string& absPath) -> juce::String
        {
            if (const auto it = embeddedMedia.find (absPath); it != embeddedMedia.end())
                return it->second;
            const juce::File f (u (absPath));
            if (! f.existsAsFile())
            {
                if (std::find (report.missingMedia.begin(), report.missingMedia.end(), absPath) == report.missingMedia.end())
                    report.missingMedia.push_back (absPath);
                report.unsupportedFields.push_back ("Missing source audio file skipped on export: " + absPath);
                return {};
            }
            auto name = juce::File::createLegalFileName (f.getFileName());
            if (name.isEmpty())
                name = "audio.wav";
            const auto stem = juce::File (name).getFileNameWithoutExtension();
            const auto ext = juce::File (name).getFileExtension();
            for (int n = 2; takenNames.count (name.toLowerCase()) > 0; ++n)
                name = stem + "_" + juce::String (n) + ext;
            takenNames.insert (name.toLowerCase());
            const auto entry = juce::String ("audio/") + name;
            embeddedMedia[absPath] = entry;
            filesToZip.emplace_back (f, entry);
            return entry;
        };

        // Precompute which mixer channels are used by MIDI tracks so patterns split cleanly across tracks.
        std::set<int> midiTrackChannels;
        for (const auto& t : song.tracks)
            if (t.kind == model::TrackKind::midi)
                midiTrackChannels.insert (t.mixerChannel);

        const auto fallbackDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                     .getChildFile ("ms-dawproj-fb-" + juce::Uuid().toString());

        for (size_t ti = 0; ti < song.tracks.size(); ++ti)
        {
            if (isCancelled (options.cancel))
            {
                (void) fallbackDir.deleteRecursively();
                report.cancelled = true;
                return core::Result::failure ("DAWproject export cancelled.");
            }

            const auto& track = song.tracks[ti];
            if (track.kind == model::TrackKind::folder)
            {
                report.unsupportedFields.push_back ("Folder track '" + track.name + "' flattened (nested folders not mapped)");
                continue;
            }
            if (track.kind == model::TrackKind::bus)
            {
                report.unsupportedFields.push_back ("Bus track '" + track.name + "' routing not mapped natively");
                continue;
            }

            const juce::String trackId = "track_" + juce::String (static_cast<int> (ti + 1));
            const juce::String chanId  = "ch_" + juce::String (static_cast<int> (ti + 1));
            const bool isMidiTrack = track.kind == model::TrackKind::midi;

            auto* trackEl = structureEl->createNewChildElement ("Track");
            trackEl->setAttribute ("id", trackId);
            trackEl->setAttribute ("name", u (track.name.empty() ? ("Track " + std::to_string (ti + 1)) : track.name));
            trackEl->setAttribute ("contentType", isMidiTrack ? "notes" : "audio");
            trackEl->setAttribute ("color", colourToHex (track.colour));

            const model::MixerChannel defaultCh;
            const auto& mc = (track.mixerChannel >= 0 && track.mixerChannel < static_cast<int> (song.mixer.size()))
                ? song.mixer[static_cast<size_t> (track.mixerChannel)]
                : defaultCh;

            auto* chEl = trackEl->createNewChildElement ("Channel");
            chEl->setAttribute ("id", chanId);
            chEl->setAttribute ("role", "regular");
            chEl->setAttribute ("audioChannels", mc.mono ? 1 : 2);
            chEl->setAttribute ("mute", (track.muted || mc.muted) ? "true" : "false");
            chEl->setAttribute ("solo", (track.solo || mc.solo) ? "true" : "false");

            auto* volEl = chEl->createNewChildElement ("Volume");
            volEl->setAttribute ("value", static_cast<double> (mc.volume));
            volEl->setAttribute ("unit", "linear");
            auto* panEl = chEl->createNewChildElement ("Pan");
            panEl->setAttribute ("value", std::clamp ((static_cast<double> (mc.pan) + 1.0) * 0.5, 0.0, 1.0));
            panEl->setAttribute ("unit", "normalized");

            bool trackHasUnsupported = false;
            if (! mc.effects.empty())
            {
                trackHasUnsupported = true;
                auto* devsEl = chEl->createNewChildElement ("Devices");
                for (const auto& fx : mc.effects)
                {
                    auto* d = devsEl->createNewChildElement (fx.isPlugin() ? "Plugin" : "Device");
                    d->setAttribute ("deviceRole", "audioFX");
                    d->setAttribute ("deviceName", u (effectDisplayLabel (fx)));
                    d->setAttribute ("enabled", fx.bypassed ? "false" : "true");
                    report.unsupportedFields.push_back (
                        "Track '" + track.name + "' insert not portable via DAWproject XML: " + effectDisplayLabel (fx));
                }
            }
            if (! mc.sends.empty())
                report.unsupportedFields.push_back ("Track '" + track.name + "' auxiliary sends (" + std::to_string (mc.sends.size()) + ") not mapped");
            if (mc.eq.active())
                report.unsupportedFields.push_back ("Track '" + track.name + "' 3-band channel EQ not mapped");

            // Track clips lane
            auto* trackLaneEl = lanesRootEl->createNewChildElement ("Lanes");
            trackLaneEl->setAttribute ("track", trackId);
            trackLaneEl->setAttribute ("timeUnit", "beats");
            auto* clipsEl = trackLaneEl->createNewChildElement ("Clips");

            for (const auto& clip : track.clips)
            {
                if (clip.kind == model::ClipKind::audio)
                {
                    const auto entryPath = ensureMediaEntry (clip.audioFile);
                    auto* clipEl = clipsEl->createNewChildElement ("Clip");
                    const juce::File srcFile (u (clip.audioFile));
                    clipEl->setAttribute ("name", srcFile.getFileNameWithoutExtension());
                    clipEl->setAttribute ("time", clip.startBeat);
                    clipEl->setAttribute ("duration", clip.lengthBeats);
                    if (clip.audioOffsetSeconds > 0.0)
                        clipEl->setAttribute ("playStart", clip.audioOffsetSeconds);
                    if (clip.fadeInBeats > 0.0)
                    {
                        clipEl->setAttribute ("fadeInTime", clip.fadeInBeats);
                        clipEl->setAttribute ("fadeTimeUnit", "beats");
                    }
                    if (clip.fadeOutBeats > 0.0)
                    {
                        clipEl->setAttribute ("fadeOutTime", clip.fadeOutBeats);
                        clipEl->setAttribute ("fadeTimeUnit", "beats");
                    }

                    int channels = 2;
                    double fileSr = 48000.0;
                    double fileDurSec = std::max (0.0, song.secondsAt (clip.endBeat()) - song.secondsAt (clip.startBeat));
                    if (srcFile.existsAsFile())
                        if (std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (srcFile)); r != nullptr && r->sampleRate > 0.0)
                        {
                            channels = static_cast<int> (std::max (1u, r->numChannels));
                            fileSr = r->sampleRate;
                            fileDurSec = static_cast<double> (r->lengthInSamples) / r->sampleRate;
                        }

                    auto* audioEl = clipEl->createNewChildElement ("Audio");
                    audioEl->setAttribute ("channels", channels);
                    audioEl->setAttribute ("sampleRate", static_cast<int> (std::lround (fileSr)));
                    audioEl->setAttribute ("duration", fileDurSec);
                    if (std::abs (clip.gain - 1.0f) > 1.0e-4f)
                        audioEl->setAttribute ("gain", static_cast<double> (clip.gain));
                    auto* fileEl = audioEl->createNewChildElement ("File");
                    fileEl->setAttribute ("path", entryPath.isNotEmpty() ? entryPath : u (clip.audioFile));
                    fileEl->setAttribute ("external", entryPath.isNotEmpty() ? "false" : "true");

                    ++report.audioClipsMapped;
                }
                else if (clip.kind == model::ClipKind::pattern)
                {
                    const auto* pat = song.findPattern (clip.patternId);
                    if (pat == nullptr)
                        continue;

                    auto* clipEl = clipsEl->createNewChildElement ("Clip");
                    clipEl->setAttribute ("name", u (pat->name));
                    clipEl->setAttribute ("time", clip.startBeat);
                    clipEl->setAttribute ("duration", clip.lengthBeats);
                    if (clip.patternOffsetBeats > 0.0)
                        clipEl->setAttribute ("playStart", clip.patternOffsetBeats);

                    auto* notesEl = clipEl->createNewChildElement ("Notes");
                    // Collect notes routed to this track's mixer channel (or all unclaimed notes if no direct channel match).
                    bool matchedChannelInst = false;
                    for (const auto& [instId, noteList] : pat->notes)
                        if (const auto* inst = song.findInstrument (instId); inst != nullptr && inst->mixerChannel == track.mixerChannel && ! noteList.empty())
                            matchedChannelInst = true;

                    for (const auto& [instId, noteList] : pat->notes)
                    {
                        const auto* inst = song.findInstrument (instId);
                        if (matchedChannelInst && (inst == nullptr || inst->mixerChannel != track.mixerChannel))
                            continue;
                        if (! matchedChannelInst && inst != nullptr && midiTrackChannels.count (inst->mixerChannel) > 0 && inst->mixerChannel != track.mixerChannel)
                            continue;

                        for (const auto& note : noteList)
                        {
                            if (note.muted)
                                continue;
                            const double relStart = note.startBeat - clip.patternOffsetBeats;
                            if (relStart < -1.0e-6 || relStart >= clip.lengthBeats - 1.0e-6)
                                continue;
                            auto* nEl = notesEl->createNewChildElement ("Note");
                            nEl->setAttribute ("time", std::max (0.0, relStart));
                            nEl->setAttribute ("duration", std::min (note.lengthBeats, clip.lengthBeats - std::max (0.0, relStart)));
                            nEl->setAttribute ("key", std::clamp (note.key, 0, 127));
                            nEl->setAttribute ("vel", std::clamp (static_cast<double> (note.velocity), 0.0, 1.0));
                            nEl->setAttribute ("rel", std::clamp (static_cast<double> (note.release), 0.0, 1.0));
                            nEl->setAttribute ("channel", static_cast<int> (note.group));
                            ++report.midiNotesMapped;
                        }
                    }
                    ++report.midiClipsMapped;
                }
            }

            ++report.tracksMapped;

            // Optional rendered audio fallback stem for tracks with unsupported inserts/devices.
            if (options.renderUnsupportedFallbacks && trackHasUnsupported && ! track.clips.empty())
            {
                const auto stemName = juce::File::createLegalFileName (u (track.name.empty() ? ("track_" + std::to_string (ti + 1)) : track.name))
                                      + "_fallback.wav";
                const auto fbFile = fallbackDir.getChildFile (stemName);
                if (renderTrackFallbackWav (song, ti, fbFile, options.fallbackSampleRate, options.cancel))
                {
                    tempFallbacksToClean.push_back (fbFile);
                    const auto entryPath = ensureMediaEntry (fbFile.getFullPathName().toStdString());
                    if (entryPath.isNotEmpty())
                    {
                        const juce::String fbTrackId = "fallback_" + juce::String (static_cast<int> (ti + 1));
                        auto* fbTrack = structureEl->createNewChildElement ("Track");
                        fbTrack->setAttribute ("id", fbTrackId);
                        fbTrack->setAttribute ("name", u (track.name) + " (Rendered Fallback)");
                        fbTrack->setAttribute ("contentType", "audio");
                        auto* fbCh = fbTrack->createNewChildElement ("Channel");
                        fbCh->setAttribute ("id", "fb_ch_" + juce::String (static_cast<int> (ti + 1)));
                        fbCh->setAttribute ("role", "regular");
                        fbCh->setAttribute ("audioChannels", 2);
                        fbCh->setAttribute ("mute", "true");
                        auto* fbVol = fbCh->createNewChildElement ("Volume");
                        fbVol->setAttribute ("value", 1.0);
                        fbVol->setAttribute ("unit", "linear");
                        auto* fbPan = fbCh->createNewChildElement ("Pan");
                        fbPan->setAttribute ("value", 0.5);
                        fbPan->setAttribute ("unit", "normalized");

                        auto* fbLane = lanesRootEl->createNewChildElement ("Lanes");
                        fbLane->setAttribute ("track", fbTrackId);
                        fbLane->setAttribute ("timeUnit", "beats");
                        auto* fbClips = fbLane->createNewChildElement ("Clips");
                        auto* fbClip = fbClips->createNewChildElement ("Clip");
                        fbClip->setAttribute ("name", u (track.name) + " Fallback");
                        fbClip->setAttribute ("time", 0.0);
                        fbClip->setAttribute ("duration", songEndBeat (song));
                        auto* fbAudio = fbClip->createNewChildElement ("Audio");
                        fbAudio->setAttribute ("channels", 2);
                        fbAudio->setAttribute ("sampleRate", static_cast<int> (std::lround (options.fallbackSampleRate)));
                        fbAudio->setAttribute ("duration", song.secondsAt (songEndBeat (song)) + 1.0);
                        auto* fbFileEl = fbAudio->createNewChildElement ("File");
                        fbFileEl->setAttribute ("path", entryPath);
                        fbFileEl->setAttribute ("external", "false");
                        ++report.fallbackStemsRendered;
                    }
                }
                else if (isCancelled (options.cancel))
                {
                    (void) fallbackDir.deleteRecursively();
                    report.cancelled = true;
                    return core::Result::failure ("DAWproject export cancelled.");
                }
            }
        }

        if (! song.automation.empty())
            report.unsupportedFields.push_back ("Parameter automation lanes (" + std::to_string (song.automation.size()) + ") not mapped in DAWproject export");
        if (! song.vcas.empty())
            report.unsupportedFields.push_back ("VCA masters (" + std::to_string (song.vcas.size()) + ") not mapped in DAWproject export");

        report.mappedSummary.push_back ("Tracks: " + std::to_string (report.tracksMapped));
        report.mappedSummary.push_back ("Audio clips (positions, offsets, fades, gain, media): " + std::to_string (report.audioClipsMapped));
        report.mappedSummary.push_back ("MIDI clips & notes: " + std::to_string (report.midiClipsMapped) + " clips, " + std::to_string (report.midiNotesMapped) + " notes");
        report.mappedSummary.push_back ("Tempo & time signature (" + std::to_string (static_cast<int> (std::lround (song.bpm))) + " BPM, "
                                        + std::to_string (report.tempoChangesMapped) + " tempo changes)");
        report.mappedSummary.push_back ("Mixer channel volume, pan, mute and solo");

        // Write archive atomically through a temporary file.
        const auto metaText = metaXml.toString();
        const auto projText = projXml.toString();

        juce::ZipFile::Builder builder;
        builder.addEntry (std::make_unique<juce::MemoryInputStream> (metaText.toRawUTF8(), metaText.getNumBytesAsUTF8(), true),
                          9, "metadata.xml", juce::Time::getCurrentTime());
        builder.addEntry (std::make_unique<juce::MemoryInputStream> (projText.toRawUTF8(), projText.getNumBytesAsUTF8(), true),
                          9, "project.xml", juce::Time::getCurrentTime());
        for (const auto& [file, entry] : filesToZip)
            builder.addFile (file, 1, entry);

        if (isCancelled (options.cancel))
        {
            (void) fallbackDir.deleteRecursively();
            report.cancelled = true;
            return core::Result::failure ("DAWproject export cancelled.");
        }

        (void) destinationFile.getParentDirectory().createDirectory();
        juce::TemporaryFile tempZip (destinationFile);
        {
            juce::FileOutputStream out (tempZip.getFile());
            if (! out.openedOk())
            {
                (void) fallbackDir.deleteRecursively();
                return core::Result::failure ("Cannot write " + destinationFile.getFullPathName().toStdString());
            }
            if (! builder.writeToStream (out, nullptr))
            {
                (void) fallbackDir.deleteRecursively();
                return core::Result::failure ("Could not write DAWproject archive.");
            }
            out.flush();
            if (out.getStatus().failed())
            {
                (void) fallbackDir.deleteRecursively();
                return core::Result::failure (out.getStatus().getErrorMessage().toStdString());
            }
        }
        (void) fallbackDir.deleteRecursively();

        if (! tempZip.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Cannot finalize " + destinationFile.getFullPathName().toStdString());

        return core::Result::success();
    }

    core::Result importDawProject (const juce::File& archiveFile,
                                   const juce::File& mediaExtractFolder,
                                   model::Project& outProject,
                                   CompatibilityReport& report,
                                   const ImportOptions& options)
    {
        report = {};
        report.isImport = true;

        if (isCancelled (options.cancel))
        {
            report.cancelled = true;
            return core::Result::failure ("DAWproject import cancelled.");
        }

        if (! archiveFile.existsAsFile())
            return core::Result::failure ("DAWproject file does not exist: " + archiveFile.getFullPathName().toStdString());

        juce::ZipFile zip (archiveFile);
        const int numEntries = zip.getNumEntries();
        if (numEntries <= 0)
            return core::Result::failure ("Archive is empty or not a valid .dawproject ZIP file.");
        if (numEntries > options.limits.maxEntries)
            return core::Result::failure ("Archive exceeds the entry limit (" + std::to_string (options.limits.maxEntries) + " files).");

        // Security pass: validate every entry path and uncompressed size BEFORE reading or extracting anything.
        std::int64_t totalUncompressed = 0;
        int projectXmlIndex = -1;
        int metadataXmlIndex = -1;
        std::vector<int> safeAudioIndices;

        for (int i = 0; i < numEntries; ++i)
        {
            const auto* entry = zip.getEntry (i);
            if (entry == nullptr)
                continue;
            const auto name = entry->filename.replaceCharacter ('\\', '/');
            if (! isSafeArchivePath (name))
                return core::Result::failure ("Archive rejected: unsafe path '" + name.toStdString() + "'.");
            if (entry->uncompressedSize < 0)
                return core::Result::failure ("Archive rejected: invalid entry size.");
            totalUncompressed += entry->uncompressedSize;
            if (totalUncompressed > options.limits.maxUncompressedBytes)
                return core::Result::failure ("Archive rejected: uncompressed size exceeds safety limit.");

            if (name.endsWithChar ('/'))
                continue;

            const auto lower = name.toLowerCase();
            if (lower == "project.xml")
            {
                if (entry->uncompressedSize > options.limits.maxXmlBytes)
                    return core::Result::failure ("Archive rejected: project.xml exceeds XML size limit.");
                projectXmlIndex = i;
            }
            else if (lower == "metadata.xml")
            {
                if (entry->uncompressedSize <= options.limits.maxXmlBytes)
                    metadataXmlIndex = i;
            }
            else if (isSafeAudioExtension (lower))
            {
                safeAudioIndices.push_back (i);
            }
            else
            {
                // Never extract or launch non-audio/executable/script entries!
                report.unsupportedFields.push_back ("Ignored non-audio archive entry (never executed): " + name.toStdString());
            }
        }

        if (projectXmlIndex < 0)
            return core::Result::failure ("Archive is missing required project.xml.");

        if (const auto freeSpace = mediaExtractFolder.getParentDirectory().getBytesFreeOnVolume();
            freeSpace > 0 && totalUncompressed + options.limits.headroomBytes > freeSpace)
            return core::Result::failure ("Not enough free disk space to unpack DAWproject media.");

        auto readZipText = [&zip] (int idx, std::int64_t maxBytes) -> juce::String
        {
            if (idx < 0)
                return {};
            std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (idx));
            if (stream == nullptr)
                return {};
            juce::MemoryBlock block;
            const auto readBytes = stream->readIntoMemoryBlock (block, static_cast<std::ptrdiff_t> (maxBytes));
            if (readBytes <= 0)
                return {};
            return juce::String::fromUTF8 (static_cast<const char*> (block.getData()), static_cast<int> (readBytes));
        };

        const auto projectXmlText = readZipText (projectXmlIndex, options.limits.maxXmlBytes);
        std::unique_ptr<juce::XmlElement> root (juce::XmlDocument::parse (projectXmlText));
        if (root == nullptr || root->getTagName() != "Project")
            return core::Result::failure ("Malformed DAWproject project.xml (missing <Project> root).");

        // Build into a fresh project so any error/cancel leaves caller's project untouched.
        model::Project imported;
        imported.tracks.clear();
        imported.patterns.clear();
        imported.instruments.clear();
        imported.tempoPoints.clear();
        if (imported.mixer.empty())
            imported.mixer.emplace_back();
        else
            imported.mixer.resize (1);

        // Optional metadata.xml
        if (metadataXmlIndex >= 0)
            if (std::unique_ptr<juce::XmlElement> meta (juce::XmlDocument::parse (readZipText (metadataXmlIndex, options.limits.maxXmlBytes)));
                meta != nullptr)
            {
                if (const auto* title = meta->getChildByName ("Title"))
                    imported.info[model::SongField::title] = title->getAllSubText().trim().toStdString();
                if (const auto* artist = meta->getChildByName ("Artist"))
                    imported.info[model::SongField::author] = artist->getAllSubText().trim().toStdString();
            }

        // Extract safe audio entries only.
        std::map<std::string, juce::File> extractedAudio;
        if (! safeAudioIndices.empty())
        {
            if (! mediaExtractFolder.createDirectory())
                return core::Result::failure ("Cannot create media folder: " + mediaExtractFolder.getFullPathName().toStdString());
            for (const int idx : safeAudioIndices)
            {
                if (isCancelled (options.cancel))
                {
                    (void) mediaExtractFolder.deleteRecursively();
                    report.cancelled = true;
                    return core::Result::failure ("DAWproject import cancelled.");
                }
                const auto* entry = zip.getEntry (idx);
                if (entry == nullptr)
                    continue;
                const auto norm = entry->filename.replaceCharacter ('\\', '/');
                const auto dest = mediaExtractFolder.getChildFile (norm);
                if (! dest.isAChildOf (mediaExtractFolder))
                {
                    (void) mediaExtractFolder.deleteRecursively();
                    return core::Result::failure ("Archive path escape blocked during extraction.");
                }
                (void) dest.getParentDirectory().createDirectory();
                std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (idx));
                juce::FileOutputStream out (dest);
                if (in == nullptr || ! out.openedOk() || out.writeFromInputStream (*in, -1) < 0)
                {
                    report.warnings.push_back ("Could not extract audio entry: " + norm.toStdString());
                    continue;
                }
                extractedAudio[norm.toStdString()] = dest;
            }
        }

        // Parse <Transport>
        if (const auto* transport = root->getChildByName ("Transport"))
        {
            if (const auto* tempo = transport->getChildByName ("Tempo"))
                imported.bpm = std::clamp (readDoubleAttr (*tempo, "value", 120.0), 20.0, 400.0);
            if (const auto* ts = transport->getChildByName ("TimeSignature"))
            {
                imported.timeSigNumerator = std::clamp (ts->getIntAttribute ("numerator", 4), 1, 16);
                imported.timeSigDenominator = std::clamp (ts->getIntAttribute ("denominator", 4), 1, 16);
            }
        }

        // Parse <Structure> tracks & channels
        struct ImportedTrackRef
        {
            model::Id trackId = model::invalidId;
            model::Id instrumentId = model::invalidId;
            int mixerChannel = 0;
            bool isNotes = false;
            std::string name;
        };
        std::map<std::string, ImportedTrackRef> trackByXmlId;

        if (const auto* structure = root->getChildByName ("Structure"))
        {
            for (const auto* trackEl : structure->getChildWithTagNameIterator ("Track"))
            {
                const auto xmlId = trackEl->getStringAttribute ("id").toStdString();
                const auto name = trackEl->getStringAttribute ("name", "Track").toStdString();
                const auto contentType = trackEl->getStringAttribute ("contentType", "audio").toLowerCase();
                const auto* chEl = trackEl->getChildByName ("Channel");
                const auto role = chEl != nullptr ? chEl->getStringAttribute ("role", "regular").toLowerCase() : juce::String ("regular");

                auto parseChannelValues = [&] (model::MixerChannel& mc, const juce::XmlElement* cEl, const std::string& label)
                {
                    if (cEl == nullptr)
                        return;
                    mc.muted = cEl->getBoolAttribute ("mute", false);
                    mc.solo = cEl->getBoolAttribute ("solo", false);
                    mc.mono = cEl->getIntAttribute ("audioChannels", 2) == 1;
                    if (const auto* vol = cEl->getChildByName ("Volume"))
                        mc.volume = static_cast<float> (std::clamp (readDoubleAttr (*vol, "value", 0.8), 0.0, 2.0));
                    if (const auto* pan = cEl->getChildByName ("Pan"))
                    {
                        const double raw = readDoubleAttr (*pan, "value", 0.5);
                        const auto unit = pan->getStringAttribute ("unit", "normalized").toLowerCase();
                        if (unit == "normalized" && raw >= 0.0 && raw <= 1.0)
                            mc.pan = static_cast<float> (std::clamp (raw * 2.0 - 1.0, -1.0, 1.0));
                        else
                            mc.pan = static_cast<float> (std::clamp (raw, -1.0, 1.0));
                    }
                    if (const auto* devs = cEl->getChildByName ("Devices"))
                    {
                        for (const auto* dev : devs->getChildIterator())
                        {
                            const auto devName = dev->getStringAttribute ("deviceName", dev->getTagName()).toStdString();
                            report.unsupportedFields.push_back (
                                label + ": unsupported device not loaded (" + devName + ")");
                        }
                    }
                    if (cEl->getChildByName ("Sends") != nullptr)
                        report.unsupportedFields.push_back (label + ": channel sends not imported");
                };

                if (role == "master")
                {
                    imported.mixer[0].name = name;
                    parseChannelValues (imported.mixer[0], chEl, "Master");
                    continue;
                }

                const bool isNotes = contentType.contains ("notes") || contentType.contains ("midi");
                const auto trId = imported.addTrack (name, isNotes ? model::TrackKind::midi : model::TrackKind::audio);
                auto* tr = imported.findTrack (trId);
                if (tr == nullptr)
                    continue;

                tr->colour = hexToColour (trackEl->getStringAttribute ("color"), tr->colour);

                imported.mixer.emplace_back();
                const int chIdx = static_cast<int> (imported.mixer.size()) - 1;
                imported.mixer[static_cast<size_t> (chIdx)].name = name;
                parseChannelValues (imported.mixer[static_cast<size_t> (chIdx)], chEl, "Track '" + name + "'");
                tr->mixerChannel = chIdx;
                tr->muted = imported.mixer[static_cast<size_t> (chIdx)].muted;
                tr->solo = imported.mixer[static_cast<size_t> (chIdx)].solo;

                model::Id instId = model::invalidId;
                if (isNotes)
                {
                    instId = imported.addInstrument (name, model::InstrumentKind::synth);
                    if (auto* inst = imported.findInstrument (instId))
                    {
                        inst->preset = "keys";
                        inst->mixerChannel = chIdx;
                        inst->colour = tr->colour;
                    }
                }

                trackByXmlId[xmlId] = { trId, instId, chIdx, isNotes, name };
                ++report.tracksMapped;
            }
        }

        // Parse <Arrangement>
        if (const auto* arrangement = root->getChildByName ("Arrangement"))
        {
            if (const auto* tempoAuto = arrangement->getChildByName ("TempoAutomation"))
            {
                for (const auto* pt : tempoAuto->getChildWithTagNameIterator ("RealPoint"))
                {
                    const double t = readDoubleAttr (*pt, "time", 0.0);
                    const double bpmVal = std::clamp (readDoubleAttr (*pt, "value", imported.bpm), 20.0, 400.0);
                    if (t <= 1.0e-6)
                        imported.bpm = bpmVal;
                    else
                    {
                        imported.tempoPoints.push_back ({ t, bpmVal });
                        ++report.tempoChangesMapped;
                    }
                }
                std::sort (imported.tempoPoints.begin(), imported.tempoPoints.end(),
                           [] (const model::TempoPoint& a, const model::TempoPoint& b) { return a.beat < b.beat; });
            }

            if (const auto* lanesRoot = arrangement->getChildByName ("Lanes"))
            {
                for (const auto* laneEl : lanesRoot->getChildWithTagNameIterator ("Lanes"))
                {
                    const auto trackKey = laneEl->getStringAttribute ("track").toStdString();
                    const auto refIt = trackByXmlId.find (trackKey);
                    if (refIt == trackByXmlId.end())
                        continue;
                    const auto& ref = refIt->second;

                    if (laneEl->getChildByName ("Points") != nullptr || laneEl->getChildByName ("Automation") != nullptr)
                        report.unsupportedFields.push_back ("Track '" + ref.name + "': automation lane not imported");

                    const auto* clipsEl = laneEl->getChildByName ("Clips");
                    if (clipsEl == nullptr)
                        continue;

                    for (const auto* clipEl : clipsEl->getChildWithTagNameIterator ("Clip"))
                    {
                        if (isCancelled (options.cancel))
                        {
                            (void) mediaExtractFolder.deleteRecursively();
                            report.cancelled = true;
                            return core::Result::failure ("DAWproject import cancelled.");
                        }

                        const double clipStart = std::max (0.0, readDoubleAttr (*clipEl, "time", 0.0));
                        const double clipDur = std::max (0.0625, readDoubleAttr (*clipEl, "duration", 4.0));
                        const double playStart = std::max (0.0, readDoubleAttr (*clipEl, "playStart", 0.0));
                        const auto clipName = clipEl->getStringAttribute ("name", "Clip").toStdString();

                        if (const auto* notesEl = clipEl->getChildByName ("Notes"))
                        {
                            auto instId = ref.instrumentId;
                            if (instId == model::invalidId)
                            {
                                instId = imported.addInstrument (ref.name, model::InstrumentKind::synth);
                                if (auto* inst = imported.findInstrument (instId))
                                {
                                    inst->preset = "keys";
                                    inst->mixerChannel = ref.mixerChannel;
                                }
                            }
                            const auto patId = imported.addPattern (clipName);
                            if (auto* pat = imported.findPattern (patId))
                            {
                                const int steps = std::clamp (static_cast<int> (std::ceil (clipDur / model::beatsPerStep)),
                                                              16, model::maxPatternSteps);
                                pat->lengthSteps = steps;
                                auto& noteVec = pat->notes[instId];
                                for (const auto* nEl : notesEl->getChildWithTagNameIterator ("Note"))
                                {
                                    model::Note note;
                                    note.id = imported.newId();
                                    note.startBeat = std::max (0.0, readDoubleAttr (*nEl, "time", 0.0));
                                    note.lengthBeats = std::max (0.03125, readDoubleAttr (*nEl, "duration", 0.25));
                                    note.key = std::clamp (nEl->getIntAttribute ("key", 60), 0, 127);
                                    note.velocity = static_cast<float> (std::clamp (readDoubleAttr (*nEl, "vel", 0.8), 0.01, 1.0));
                                    note.release = static_cast<float> (std::clamp (readDoubleAttr (*nEl, "rel", 0.5), 0.0, 1.0));
                                    note.group = static_cast<std::uint8_t> (std::clamp (nEl->getIntAttribute ("channel", 0), 0, model::noteGroups - 1));
                                    noteVec.push_back (std::move (note));
                                    ++report.midiNotesMapped;
                                }
                            }
                            const auto clipId = imported.addPatternClip (ref.trackId, patId, clipStart);
                            if (auto* tr = imported.findTrack (ref.trackId))
                                for (auto& c : tr->clips)
                                    if (c.id == clipId)
                                    {
                                        c.lengthBeats = clipDur;
                                        c.patternOffsetBeats = playStart;
                                    }
                            ++report.midiClipsMapped;
                        }
                        else if (const auto* audioEl = clipEl->getChildByName ("Audio"))
                        {
                            const auto* fileEl = audioEl->getChildByName ("File");
                            const auto relPath = fileEl != nullptr ? fileEl->getStringAttribute ("path").replaceCharacter ('\\', '/').toStdString() : std::string();
                            const bool isExternal = fileEl != nullptr && fileEl->getBoolAttribute ("external", false);

                            std::string resolvedPath;
                            if (const auto it = extractedAudio.find (relPath); it != extractedAudio.end())
                                resolvedPath = it->second.getFullPathName().toStdString();
                            else if (isExternal && ! relPath.empty() && juce::File (u (relPath)).existsAsFile())
                                resolvedPath = relPath;
                            else if (! relPath.empty())
                            {
                                report.missingMedia.push_back (relPath);
                                report.unsupportedFields.push_back ("Track '" + ref.name + "': missing audio media (" + relPath + ")");
                                resolvedPath = relPath;
                            }

                            const auto clipId = imported.addAudioClip (ref.trackId, resolvedPath, clipStart, clipDur);
                            if (auto* tr = imported.findTrack (ref.trackId))
                                for (auto& c : tr->clips)
                                    if (c.id == clipId)
                                    {
                                        c.audioOffsetSeconds = playStart;
                                        c.gain = static_cast<float> (std::clamp (readDoubleAttr (*audioEl, "gain", 1.0), 0.0, 4.0));
                                        const double rawFadeIn = std::max (0.0, readDoubleAttr (*clipEl, "fadeInTime", 0.0));
                                        const double rawFadeOut = std::max (0.0, readDoubleAttr (*clipEl, "fadeOutTime", 0.0));
                                        const auto fadeUnit = clipEl->getStringAttribute ("fadeTimeUnit", "beats").toLowerCase();
                                        if (fadeUnit == "seconds")
                                        {
                                            c.fadeInBeats = imported.beatsForSeconds (clipStart, rawFadeIn);
                                            c.fadeOutBeats = imported.beatsForSeconds (clipStart + clipDur, rawFadeOut);
                                        }
                                        else
                                        {
                                            c.fadeInBeats = rawFadeIn;
                                            c.fadeOutBeats = rawFadeOut;
                                        }
                                    }
                            ++report.audioClipsMapped;
                        }
                    }
                }
            }
        }

        report.mappedSummary.push_back ("Tracks: " + std::to_string (report.tracksMapped));
        report.mappedSummary.push_back ("Audio clips (positions, offsets, fades, gain): " + std::to_string (report.audioClipsMapped));
        report.mappedSummary.push_back ("MIDI clips & notes: " + std::to_string (report.midiClipsMapped) + " clips, " + std::to_string (report.midiNotesMapped) + " notes");
        report.mappedSummary.push_back ("Tempo & time signature (" + std::to_string (static_cast<int> (std::lround (imported.bpm))) + " BPM, "
                                        + std::to_string (report.tempoChangesMapped) + " tempo changes)");
        report.mappedSummary.push_back ("Mixer channel levels, pan, mute and solo");

        outProject = std::move (imported);
        return core::Result::success();
    }
}
