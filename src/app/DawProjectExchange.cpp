#include "DawProjectExchange.h"
#include "Export.h"

#include <ms/dsp/Effects.h>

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

        /** The song with only what `track` needs to sound: its own clips, the instruments they play
            and the effects its signal goes through. The player runs every effect of every channel,
            also silent ones, so rendering each track from the whole song took (tracks x all
            effects) and read every audio file again for every track. */
        model::Project songForTrack (const model::Project& song, size_t trackIndex)
        {
            auto copy = song;
            copy.clearListeners();
            copy.loopEnabled = false;

            // Other tracks keep their automation clips, which may move this track's channel. Nothing
            // stays muted: a muted folder would silence the track inside it.
            for (size_t i = 0; i < copy.tracks.size(); ++i)
            {
                auto& t = copy.tracks[i];
                if (i != trackIndex)
                {
                    const bool audible = song.isTrackAudible (song.tracks[i]);
                    std::erase_if (t.clips, [audible] (const model::Clip& c) { return ! audible || c.kind != model::ClipKind::automation; });
                    t.frozenStems.clear();
                }
                t.solo = false;
                t.muted = false;
            }

            std::set<model::Id> played;
            for (const auto& c : copy.tracks[trackIndex].clips)
                if (c.kind == model::ClipKind::pattern)
                    if (const auto* p = song.findPattern (c.patternId))
                    {
                        for (const auto& entry : p->steps)    played.insert (entry.first);
                        for (const auto& entry : p->notes)    played.insert (entry.first);
                        for (const auto& entry : p->controls) played.insert (entry.first);
                    }
            std::erase_if (copy.instruments, [&played] (const model::Instrument& i) { return played.count (i.id) == 0; });

            // Channels the signal can reach: the track's own, then its outputs and sends.
            const int channels = static_cast<int> (copy.mixer.size());
            const int target = copy.tracks[trackIndex].mixerChannel;
            std::set<int> reached { 0 };
            std::vector<int> next { target };
            while (! next.empty())
            {
                const int c = next.back();
                next.pop_back();
                if (c <= 0 || c >= channels || ! reached.insert (c).second)
                    continue;
                next.push_back (copy.mixer[static_cast<size_t> (c)].output);
                for (const auto& send : copy.mixer[static_cast<size_t> (c)].sends)
                    next.push_back (send.target);
                for (const auto& lane : copy.automation)
                    if (lane.target == model::AutomationTarget::sendLevel && lane.channel == c)
                        next.push_back (lane.sendTarget);
            }
            for (int c = 1; c < channels; ++c)
            {
                auto& mc = copy.mixer[static_cast<size_t> (c)];
                mc.solo = c == target;
                if (c == target)
                    mc.muted = false;
                if (reached.count (c) == 0)
                {
                    mc.effects.clear();
                    mc.sends.clear();
                }
            }
            return copy;
        }

        constexpr double fallbackTailSeconds = 1.0;

        /** Renders a single track's wet signal offline as a 24-bit WAV fallback stem. `progress`
            gets 0..1 of this stem. */
        core::Result renderTrackFallbackWav (const model::Project& song, size_t trackIndex, const juce::File& wavOut,
                                             const ExportOptions& options, const std::function<void (float)>& progress)
        {
            (void) wavOut.getParentDirectory().createDirectory();
            std::unique_ptr<juce::OutputStream> outStream = wavOut.createOutputStream();
            if (outStream == nullptr)
                return core::Result::failure ("cannot write a temporary file");
            juce::WavAudioFormat wav;
            auto writer = wav.createWriterFor (
                outStream,
                juce::AudioFormatWriterOptions {}
                    .withSampleRate (options.fallbackSampleRate)
                    .withNumChannels (2)
                    .withBitsPerSample (24));
            if (writer == nullptr)
                return core::Result::failure ("cannot write 24-bit WAV at this sample rate");

            const auto only = songForTrack (song, trackIndex);
            const double endBeat = songEndBeat (song);
            const double total = std::max (1.0, (song.secondsAt (endBeat) + fallbackTailSeconds) * options.fallbackSampleRate);
            double done = 0.0;
            bool writeFailed = false;
            const bool finished = renderSong (only, 0.0, endBeat, fallbackTailSeconds, options.fallbackSampleRate,
                                              [&] (juce::AudioBuffer<float>& block, int n)
                                              {
                                                  if (isCancelled (options.cancel))
                                                      return false;
                                                  writeFailed = ! writer->writeFromAudioSampleBuffer (block, 0, n);
                                                  done += n;
                                                  progress (static_cast<float> (std::min (1.0, done / total)));
                                                  return ! writeFailed;
                                              },
                                              options.pluginPolicy);
            if (writeFailed)
                return core::Result::failure ("writing failed (is the disk full?)");
            return finished ? core::Result::success() : core::Result::failure ("cancelled");
        }

        /** An audio file on its way into the archive. It reports each piece it hands over, stops
            when `onRead` returns false, and turns a file that ends early or cannot be read into an
            error: JUCE's zip writer would otherwise ask for the missing bytes forever. */
        class MediaStream final : public juce::InputStream
        {
        public:
            MediaStream (const juce::File& f, std::function<bool (int)> callback)
                : file (f), length (f.getSize()), onRead (std::move (callback)) {}

            juce::int64 getTotalLength() override { return length; }
            juce::int64 getPosition() override { return position; }
            bool setPosition (juce::int64) override { return false; }
            bool isExhausted() override { return position >= length; }

            int read (void* dest, int maxBytes) override
            {
                if (in == nullptr)   // opened when its turn comes, so a big song does not hold hundreds open
                    in = file.createInputStream();
                if (in == nullptr)
                    return -1;
                const int n = in->read (dest, static_cast<int> (std::min<juce::int64> (maxBytes, length - position)));
                if (n <= 0 || ! onRead (n))
                    return -1;
                position += n;
                if (isExhausted())
                    in.reset();
                return n;
            }

        private:
            juce::File file;
            juce::int64 length = 0, position = 0;
            std::function<bool (int)> onRead;
            std::unique_ptr<juce::FileInputStream> in;
        };

        struct ScopedFolder
        {
            juce::File dir;
            ~ScopedFolder() { (void) dir.deleteRecursively(); }
        };

        juce::String gigabytes (std::int64_t bytes)
        {
            return juce::String (static_cast<double> (bytes) / (1024.0 * 1024.0 * 1024.0), 1) + " GB";
        }

        bool wantsFallback (const model::Project& song, const model::Track& t)
        {
            return t.kind != model::TrackKind::folder && t.kind != model::TrackKind::bus && ! t.clips.empty()
                && t.mixerChannel >= 0 && t.mixerChannel < static_cast<int> (song.mixer.size())
                && ! song.mixer[static_cast<size_t> (t.mixerChannel)].effects.empty();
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

        // What there is to do: a stem for each track that needs one, then packing the audio.
        int fallbacksWanted = 0;
        std::int64_t expectedBytes = 0;
        {
            std::set<std::string> counted;
            for (const auto& t : song.tracks)
            {
                if (options.renderUnsupportedFallbacks && wantsFallback (song, t))
                    ++fallbacksWanted;
                for (const auto& c : t.clips)
                    if (c.kind == model::ClipKind::audio && counted.insert (c.audioFile).second)
                        expectedBytes += juce::File (u (c.audioFile)).getSize();
            }
            constexpr double bytesPerFrame = 6.0;   // 24-bit stereo
            const auto stemBytes = static_cast<std::int64_t> ((song.secondsAt (songEndBeat (song)) + fallbackTailSeconds) * options.fallbackSampleRate * bytesPerFrame);
            expectedBytes += stemBytes * fallbacksWanted;
        }
        if (expectedBytes > maxArchiveBytes)
            return core::Result::failure (("This song needs about " + gigabytes (expectedBytes) + " of audio, and a .dawproject file holds at most 4 GB. "
                                           + (fallbacksWanted > 0 ? "Choose \"Export editable XML/media only\", or export stems from the Export window instead."
                                                                  : "Export stems from the Export window instead.")).toStdString());

        constexpr float renderShare = 0.9f;   // of the bar, when there are stems to render
        const float packFrom = fallbacksWanted > 0 ? renderShare : 0.0f;
        const auto report01 = [&options] (float p, const juce::String& stage)
        {
            if (options.progress)
                options.progress (std::clamp (p, 0.0f, 1.0f), stage);
        };
        report01 (0.0f, "Reading the song");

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

        // Channels, rate and length of each audio file, read once however many clips use it.
        struct MediaInfo { int channels = 2; double sampleRate = 0.0, seconds = 0.0; };
        std::map<std::string, MediaInfo> mediaInfo;
        auto infoFor = [&] (const std::string& path) -> const MediaInfo&
        {
            const auto [it, isNew] = mediaInfo.try_emplace (path);
            if (isNew)
                if (const juce::File f (u (path)); f.existsAsFile())
                    if (std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (f)); r != nullptr && r->sampleRate > 0.0)
                        it->second = { static_cast<int> (std::max (1u, r->numChannels)), r->sampleRate,
                                       static_cast<double> (r->lengthInSamples) / r->sampleRate };
            return it->second;
        };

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

        const ScopedFolder fallbacks { juce::File::getSpecialLocation (juce::File::tempDirectory)
                                           .getChildFile ("ms-dawproj-fb-" + juce::Uuid().toString()) };
        int fallbackNumber = 0;

        for (size_t ti = 0; ti < song.tracks.size(); ++ti)
        {
            if (isCancelled (options.cancel))
            {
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

            if (! mc.effects.empty())
            {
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
                    if (const auto& info = infoFor (clip.audioFile); info.sampleRate > 0.0)
                    {
                        channels = info.channels;
                        fileSr = info.sampleRate;
                        fileDurSec = info.seconds;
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
            if (options.renderUnsupportedFallbacks && wantsFallback (song, track))
            {
                const auto stage = "Rendering " + u (track.name) + " (" + juce::String (++fallbackNumber) + " of " + juce::String (fallbacksWanted) + ")";
                const auto stemProgress = [&] (float p)
                {
                    report01 (renderShare * (static_cast<float> (fallbackNumber - 1) + p) / static_cast<float> (fallbacksWanted), stage);
                };
                stemProgress (0.0f);
                const auto stemName = juce::File::createLegalFileName (u (track.name.empty() ? ("track_" + std::to_string (ti + 1)) : track.name))
                                      + "_fallback.wav";
                // A folder each: two tracks may have the same name.
                const auto fbFile = fallbacks.dir.getChildFile (juce::String (static_cast<int> (ti + 1))).getChildFile (stemName);
                const auto rendered = renderTrackFallbackWav (song, ti, fbFile, options, stemProgress);
                if (rendered.ok())
                {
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
                    report.cancelled = true;
                    return core::Result::failure ("DAWproject export cancelled.");
                }
                else
                {
                    report.warnings.push_back ("No fallback stem for track '" + track.name + "': " + rendered.message());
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

        // Audio is stored, not compressed: deflate saves little on 24-bit audio and made
        // packing about 15 times slower (ADR-0228).
        std::int64_t packTotal = 0, packed = 0, lastReport = 0;
        for (const auto& [file, entry] : filesToZip)
            packTotal += file.getSize();
        if (packTotal > ImportOptions {}.limits.maxUncompressedBytes)
            report.warnings.push_back ("This file holds " + gigabytes (packTotal).toStdString() + " of audio. Other DAWs can open it, but Music Studio imports DAWproject files up to 2 GB.");
        const auto destinationFolder = destinationFile.getParentDirectory();
        (void) destinationFolder.createDirectory();
        if (const auto room = destinationFolder.getBytesFreeOnVolume(); room > 0 && room < packTotal + Limits {}.headroomBytes)
            return core::Result::failure (("Not enough free disk space: the export needs about " + gigabytes (packTotal + Limits {}.headroomBytes)
                                           + " and the disk has " + gigabytes (room) + ".").toStdString());
        for (const auto& [file, entry] : filesToZip)
        {
            const auto name = file.getFileName();
            builder.addEntry (std::make_unique<MediaStream> (file, [&, name] (int bytes)
                              {
                                  packed += bytes;
                                  if (packed - lastReport >= 1024 * 1024 || packed >= packTotal)
                                  {
                                      lastReport = packed;
                                      report01 (packFrom + (1.0f - packFrom) * static_cast<float> (static_cast<double> (packed) / static_cast<double> (std::max<std::int64_t> (1, packTotal))),
                                                "Packing " + name);
                                  }
                                  return ! isCancelled (options.cancel);
                              }),
                              0, entry, file.getLastModificationTime());
        }

        if (isCancelled (options.cancel))
        {
            report.cancelled = true;
            return core::Result::failure ("DAWproject export cancelled.");
        }

        report01 (packFrom, "Packing the audio files");
        juce::TemporaryFile tempZip (destinationFile);
        {
            juce::FileOutputStream out (tempZip.getFile());
            if (! out.openedOk())
            {
                return core::Result::failure ("Cannot write " + destinationFile.getFullPathName().toStdString());
            }
            const bool written = builder.writeToStream (out, nullptr);
            if (isCancelled (options.cancel))
            {
                report.cancelled = true;
                return core::Result::failure ("DAWproject export cancelled.");
            }
            if (! written)
                return core::Result::failure ("Could not pack the audio: a file the song uses could not be read to its end.");
            out.flush();
            if (out.getStatus().failed())
            {
                return core::Result::failure (out.getStatus().getErrorMessage().toStdString());
            }
        }

        if (! tempZip.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Cannot finalize " + destinationFile.getFullPathName().toStdString());
        report01 (1.0f, "Done");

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
