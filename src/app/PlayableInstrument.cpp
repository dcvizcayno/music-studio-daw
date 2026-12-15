#include "PlayableInstrument.h"

#include <ms/engine/ProjectPlayer.h>

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <set>

namespace ms::app::playableInstrument
{
    namespace
    {
        juce::String u (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }

        bool cancelled (const std::atomic<bool>* flag) noexcept
        {
            return flag != nullptr && flag->load (std::memory_order_relaxed);
        }

        bool isSafeEntry (const juce::String& raw)
        {
            if (raw.isEmpty())
                return false;
            const auto norm = raw.replaceCharacter ('\\', '/');
            if (norm.startsWithChar ('/') || norm.containsChar (':'))
                return false;
            for (int i = 0; i < norm.length(); ++i)
                if (norm[i] < 32)
                    return false;
            for (const auto& part : juce::StringArray::fromTokens (norm, "/", {}))
                if (part == ".." || part == ".")
                    return false;
            return true;
        }

        std::vector<int> normalizedVelocities (const std::vector<int>& raw)
        {
            std::vector<int> v;
            for (int x : raw)
                v.push_back (std::clamp (x, 1, 127));
            if (v.empty())
                v.push_back (100);
            std::sort (v.begin(), v.end());
            v.erase (std::unique (v.begin(), v.end()), v.end());
            return v;
        }

        bool writeWav24 (const juce::File& file, const juce::AudioBuffer<float>& buf, int numFrames, double sr)
        {
            if (numFrames <= 0)
                return false;
            (void) file.getParentDirectory().createDirectory();
            (void) file.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> out = file.createOutputStream();
            if (out == nullptr)
                return false;
            auto writer = wav.createWriterFor (
                out,
                juce::AudioFormatWriterOptions {}
                    .withSampleRate (sr)
                    .withNumChannels (buf.getNumChannels())
                    .withBitsPerSample (24));
            return writer != nullptr && writer->writeFromAudioSampleBuffer (buf, 0, numFrames);
        }

        /** Renders a single note-on + hold + note-off + tail from an isolated ProjectPlayer. */
        bool renderNoteTake (engine::ProjectPlayer& player,
                             model::Id instId,
                             int key,
                             int vel7,
                             double holdSec,
                             double tailSec,
                             double sr,
                             juce::AudioBuffer<float>& mainOut,
                             juce::AudioBuffer<float>* releaseOut,
                             const std::atomic<bool>* cancel)
        {
            constexpr int blockSize = 256;
            const int holdFrames = std::max (blockSize, static_cast<int> (std::lround (holdSec * sr)));
            const int tailFrames = std::max (blockSize, static_cast<int> (std::lround (tailSec * sr)));
            const int totalFrames = holdFrames + tailFrames;

            mainOut.setSize (2, totalFrames);
            mainOut.clear();
            if (releaseOut != nullptr)
            {
                releaseOut->setSize (2, tailFrames);
                releaseOut->clear();
            }

            player.stop();
            player.setLiveInstrument (instId);
            player.previewNote (instId, key, static_cast<float> (vel7) / 127.0f, true);

            juce::MidiBuffer emptyMidi;
            bool sentOff = false;
            int done = 0;
            while (done < totalFrames)
            {
                if (cancelled (cancel))
                {
                    player.previewNote (instId, key, 0.0f, false);
                    return false;
                }
                if (! sentOff && done >= holdFrames)
                {
                    player.previewNote (instId, key, 0.0f, false);
                    sentOff = true;
                }
                const int n = std::min (blockSize, totalFrames - done);
                float* chans[2] { mainOut.getWritePointer (0, done), mainOut.getWritePointer (1, done) };
                player.process (chans, 2, n, emptyMidi);
                done += n;
            }

            // Copy post-note-off portion (with short fade-in/out) as optional release-trigger sample.
            if (releaseOut != nullptr)
            {
                for (int ch = 0; ch < 2; ++ch)
                {
                    const auto* src = mainOut.getReadPointer (ch, holdFrames);
                    auto* dst = releaseOut->getWritePointer (ch);
                    const int fadeIn = std::min (64, tailFrames / 4);
                    const int fadeOut = std::min (256, tailFrames / 2);
                    for (int i = 0; i < tailFrames; ++i)
                    {
                        float env = 1.0f;
                        if (i < fadeIn)
                            env = static_cast<float> (i) / static_cast<float> (std::max (1, fadeIn));
                        else if (i >= tailFrames - fadeOut)
                            env = static_cast<float> (tailFrames - 1 - i) / static_cast<float> (std::max (1, fadeOut));
                        dst[i] = src[i] * env;
                    }
                }
            }
            return true;
        }
    }

    std::vector<int> sampledKeysFor (const AutoSampleConfig& config)
    {
        const int lo = std::clamp (config.lowKey, 0, 127);
        const int hi = std::clamp (config.highKey, lo, 127);
        const int step = std::clamp (config.keyStep, 1, 24);
        std::vector<int> keys;
        for (int k = lo; k <= hi; k += step)
            keys.push_back (k);
        if (keys.empty() || keys.back() != hi)
            keys.push_back (hi);
        return keys;
    }

    CaptureEstimate estimateCapture (const AutoSampleConfig& config)
    {
        const auto keys = sampledKeysFor (config);
        const auto vels = normalizedVelocities (config.velocities);
        const int rrs = std::clamp (config.roundRobins, 1, 4);
        const double sr = std::clamp (config.sampleRate, 22050.0, 192000.0);
        const double holdSec = std::clamp (config.noteHoldSeconds, 0.1, 10.0);
        const double tailSec = std::clamp (config.releaseTailSeconds, 0.05, 8.0);

        CaptureEstimate est;
        est.rootKeys = static_cast<int> (keys.size());
        est.velocityLayers = static_cast<int> (vels.size());
        est.roundRobins = rrs;
        const int mainFiles = est.rootKeys * est.velocityLayers * rrs;
        const int relFiles = config.captureRelease ? est.rootKeys : 0;
        est.totalFiles = mainFiles + relFiles;

        // 24-bit stereo WAV = 6 bytes/frame + 44-byte header
        const auto mainBytes = static_cast<std::int64_t> (std::ceil ((holdSec + tailSec) * sr)) * 6 + 44;
        const auto relBytes = static_cast<std::int64_t> (std::ceil (tailSec * sr)) * 6 + 44;
        est.estimatedBytes = static_cast<std::int64_t> (mainFiles) * mainBytes
                           + static_cast<std::int64_t> (relFiles) * relBytes;
        return est;
    }

    std::string checkCapturePermitted (const model::Project& song,
                                       model::Id instrumentId,
                                       const std::function<bool (const std::string& pluginPath)>& isPluginBlocked)
    {
        const auto* inst = song.findInstrument (instrumentId);
        if (inst == nullptr)
            return "Source instrument was not found in the song.";
        if (inst->kind == model::InstrumentKind::plugin)
        {
            if (inst->pluginPath.empty())
                return "Plugin instrument has no valid path.";
            if (isPluginBlocked && isPluginBlocked (inst->pluginPath))
                return "Cannot auto-sample a disabled or quarantined plugin.";
        }
        return {};
    }

    core::Result captureInstrument (const model::Project& song,
                                    model::Id instrumentId,
                                    const AutoSampleConfig& config,
                                    const juce::File& outputFolder,
                                    model::SamplerSettings& outSettings,
                                    bool* cancelledOut,
                                    const ProgressCallback& progress,
                                    const std::atomic<bool>* cancel,
                                    const std::function<bool (const std::string&)>& isPluginBlocked)
    {
        if (cancelledOut != nullptr)
            *cancelledOut = false;

        if (const auto err = checkCapturePermitted (song, instrumentId, isPluginBlocked); ! err.empty())
            return core::Result::failure (err);

        if (cancelled (cancel))
        {
            if (cancelledOut != nullptr) *cancelledOut = true;
            return core::Result::failure ("Auto-sampling cancelled.");
        }

        const auto keys = sampledKeysFor (config);
        const auto vels = normalizedVelocities (config.velocities);
        const int rrs = std::clamp (config.roundRobins, 1, 4);
        const double sr = std::clamp (config.sampleRate, 22050.0, 192000.0);
        const double holdSec = std::clamp (config.noteHoldSeconds, 0.1, 10.0);
        const double tailSec = std::clamp (config.releaseTailSeconds, 0.05, 8.0);
        const int totalSteps = static_cast<int> (keys.size() * vels.size()) * rrs;

        // Isolate the target instrument inside a clean temporary project copy so existing songs stay untouched.
        const auto* srcInst = song.findInstrument (instrumentId);
        model::Project isolated;
        isolated.bpm = song.bpm;
        isolated.instruments.clear();
        isolated.tracks.clear();
        isolated.patterns.clear();
        auto instCopy = *srcInst;
        instCopy.mixerChannel = 0;   // render direct cleanly without unrelated channel mute/sends
        instCopy.muted = false;
        instCopy.solo = false;
        isolated.instruments.push_back (instCopy);

        engine::ProjectPlayer player;
        player.prepare (sr, 256);
        player.setProject (isolated);

        const bool existedBefore = outputFolder.isDirectory();
        if (! existedBefore && ! outputFolder.createDirectory())
            return core::Result::failure ("Cannot create output folder: " + outputFolder.getFullPathName().toStdString());

        std::vector<juce::File> writtenFiles;
        auto cleanupPartial = [&]
        {
            for (const auto& f : writtenFiles)
                (void) f.deleteFile();
            if (! existedBefore)
                (void) outputFolder.deleteRecursively();
        };

        model::SamplerSettings built;
        built.oneShot = false;
        built.attack = 0.0f;
        built.decay = 0.0f;
        built.sustain = 1.0f;
        built.release = 0.08f;

        int step = 0;
        juce::AudioBuffer<float> mainBuf, relBuf;

        for (size_t ki = 0; ki < keys.size(); ++ki)
        {
            const int rootKey = keys[ki];
            const int lowKey = (ki == 0) ? 0 : ((keys[ki - 1] + rootKey) / 2 + 1);
            const int highKey = (ki + 1 == keys.size()) ? 127 : ((rootKey + keys[ki + 1]) / 2);

            for (size_t vi = 0; vi < vels.size(); ++vi)
            {
                const int vel = vels[vi];
                const int lowVel = (vi == 0) ? 1 : ((vels[vi - 1] + vel) / 2 + 1);
                const int highVel = (vi + 1 == vels.size()) ? 127 : ((vel + vels[vi + 1]) / 2);

                for (int rr = 0; rr < rrs; ++rr)
                {
                    if (cancelled (cancel))
                    {
                        cleanupPartial();
                        if (cancelledOut != nullptr) *cancelledOut = true;
                        return core::Result::failure ("Auto-sampling cancelled.");
                    }

                    const bool wantRelease = config.captureRelease && vi + 1 == vels.size() && rr == 0;
                    if (progress)
                        progress (step, totalSteps,
                                  "Sampling " + juce::MidiMessage::getMidiNoteName (rootKey, true, true, 4)
                                      + " vel " + juce::String (vel)
                                      + (rrs > 1 ? (" (RR " + juce::String (rr + 1) + "/" + juce::String (rrs) + ")") : juce::String()));

                    if (! renderNoteTake (player, instCopy.id, rootKey, vel, holdSec, tailSec, sr,
                                          mainBuf, wantRelease ? &relBuf : nullptr, cancel))
                    {
                        cleanupPartial();
                        if (cancelledOut != nullptr) *cancelledOut = true;
                        return core::Result::failure ("Auto-sampling cancelled.");
                    }

                    const auto fileName = juce::String::formatted ("k%03d_v%03d_rr%d.wav", rootKey, vel, rr + 1);
                    const auto wavFile = outputFolder.getChildFile (fileName);
                    if (! writeWav24 (wavFile, mainBuf, mainBuf.getNumSamples(), sr))
                    {
                        cleanupPartial();
                        return core::Result::failure ("Failed writing captured sample: " + wavFile.getFullPathName().toStdString());
                    }
                    writtenFiles.push_back (wavFile);

                    model::SamplerZone z;
                    z.file = wavFile.getFullPathName().toStdString();
                    z.rootKey = rootKey;
                    z.lowKey = lowKey;
                    z.highKey = highKey;
                    z.lowVelocity = lowVel;
                    z.highVelocity = highVel;
                    z.roundRobinGroup = rrs > 1 ? 1 : 0;
                    z.releaseTrigger = false;
                    built.zones.push_back (std::move (z));

                    if (wantRelease)
                    {
                        const auto relName = juce::String::formatted ("k%03d_release.wav", rootKey);
                        const auto relFile = outputFolder.getChildFile (relName);
                        if (writeWav24 (relFile, relBuf, relBuf.getNumSamples(), sr))
                        {
                            writtenFiles.push_back (relFile);
                            model::SamplerZone rz;
                            rz.file = relFile.getFullPathName().toStdString();
                            rz.rootKey = rootKey;
                            rz.lowKey = lowKey;
                            rz.highKey = highKey;
                            rz.lowVelocity = 1;
                            rz.highVelocity = 127;
                            rz.roundRobinGroup = 0;
                            rz.releaseTrigger = true;
                            built.zones.push_back (std::move (rz));
                        }
                    }

                    ++step;
                }
            }
        }

        if (progress)
            progress (totalSteps, totalSteps, "Capture complete.");

        if (! built.zones.empty())
            built.file = built.zones.front().file;
        outSettings = std::move (built);
        return core::Result::success();
    }

    core::Result savePackage (const std::string& instrumentName,
                              const model::SamplerSettings& settings,
                              const juce::File& destinationFile)
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("format", "msinstrument");
        root->setProperty ("version", 1);
        root->setProperty ("name", u (instrumentName.empty() ? std::string ("Playable Instrument") : instrumentName));
        root->setProperty ("rootKey", settings.rootKey);
        root->setProperty ("pitch", static_cast<double> (settings.pitch));
        root->setProperty ("attack", static_cast<double> (settings.attack));
        root->setProperty ("decay", static_cast<double> (settings.decay));
        root->setProperty ("sustain", static_cast<double> (settings.sustain));
        root->setProperty ("release", static_cast<double> (settings.release));
        root->setProperty ("oneShot", settings.oneShot);
        root->setProperty ("reverse", settings.reverse);
        root->setProperty ("cutGroup", settings.cutGroup);

        std::map<std::string, juce::String> entryByPath;
        std::set<juce::String> takenNames;
        std::vector<std::pair<juce::File, juce::String>> mediaToZip;

        auto addMedia = [&] (const std::string& path) -> juce::String
        {
            if (path.empty())
                return {};
            if (const auto it = entryByPath.find (path); it != entryByPath.end())
                return it->second;
            const juce::File f (u (path));
            if (! f.existsAsFile())
                return {};
            auto name = juce::File::createLegalFileName (f.getFileName());
            if (name.isEmpty())
                name = "sample.wav";
            const auto stem = juce::File (name).getFileNameWithoutExtension();
            const auto ext = juce::File (name).getFileExtension();
            for (int n = 2; takenNames.count (name.toLowerCase()) > 0; ++n)
                name = stem + "_" + juce::String (n) + ext;
            takenNames.insert (name.toLowerCase());
            const auto entry = juce::String ("Samples/") + name;
            entryByPath[path] = entry;
            mediaToZip.emplace_back (f, entry);
            return entry;
        };

        if (const auto mainEntry = addMedia (settings.file); mainEntry.isNotEmpty())
            root->setProperty ("file", mainEntry);

        juce::Array<juce::var> zArr;
        for (const auto& z : settings.zones)
        {
            const auto entry = addMedia (z.file);
            if (entry.isEmpty())
                return core::Result::failure ("Cannot package missing zone sample: " + z.file);
            auto* zo = new juce::DynamicObject();
            zo->setProperty ("file", entry);
            zo->setProperty ("rootKey", z.rootKey);
            zo->setProperty ("lowKey", z.lowKey);
            zo->setProperty ("highKey", z.highKey);
            zo->setProperty ("lowVel", z.lowVelocity);
            zo->setProperty ("highVel", z.highVelocity);
            zo->setProperty ("rrGroup", z.roundRobinGroup);
            zo->setProperty ("releaseTrigger", z.releaseTrigger);
            zo->setProperty ("gainDb", static_cast<double> (z.gainDb));
            zo->setProperty ("tuneCents", static_cast<double> (z.tuneCents));
            zArr.add (juce::var (zo));
        }
        root->setProperty ("zones", zArr);

        const auto jsonText = juce::JSON::toString (juce::var (root), true);
        juce::ZipFile::Builder builder;
        builder.addEntry (std::make_unique<juce::MemoryInputStream> (jsonText.toRawUTF8(), jsonText.getNumBytesAsUTF8(), true),
                          9, "instrument.json", juce::Time::getCurrentTime());
        for (const auto& [file, entry] : mediaToZip)
            builder.addFile (file, 1, entry);

        (void) destinationFile.getParentDirectory().createDirectory();
        juce::TemporaryFile temp (destinationFile);
        {
            juce::FileOutputStream out (temp.getFile());
            if (! out.openedOk() || ! builder.writeToStream (out, nullptr))
                return core::Result::failure ("Could not write .msinstrument package.");
            out.flush();
            if (out.getStatus().failed())
                return core::Result::failure (out.getStatus().getErrorMessage().toStdString());
        }
        if (! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Could not finalize .msinstrument package.");
        return core::Result::success();
    }

    core::Result loadPackage (const juce::File& packageFile,
                              const juce::File& mediaExtractFolder,
                              std::string& outName,
                              model::SamplerSettings& outSettings,
                              const PackageLimits& limits)
    {
        if (! packageFile.existsAsFile())
            return core::Result::failure ("Instrument package not found: " + packageFile.getFullPathName().toStdString());

        juce::ZipFile zip (packageFile);
        const int count = zip.getNumEntries();
        if (count <= 0 || count > limits.maxEntries)
            return core::Result::failure ("Invalid or oversized .msinstrument archive.");

        int jsonIndex = -1;
        std::int64_t totalBytes = 0;
        std::vector<int> sampleEntries;
        for (int i = 0; i < count; ++i)
        {
            const auto* e = zip.getEntry (i);
            if (e == nullptr)
                continue;
            const auto name = e->filename.replaceCharacter ('\\', '/');
            if (! isSafeEntry (name))
                return core::Result::failure ("Unsafe path inside .msinstrument archive: " + name.toStdString());
            if (e->uncompressedSize < 0)
                return core::Result::failure ("Corrupt entry size inside .msinstrument archive.");
            totalBytes += e->uncompressedSize;
            if (totalBytes > limits.maxUncompressedBytes)
                return core::Result::failure ("Uncompressed .msinstrument size exceeds safety limit.");

            const auto lower = name.toLowerCase();
            if (lower == "instrument.json")
            {
                if (e->uncompressedSize > limits.maxJsonBytes)
                    return core::Result::failure ("instrument.json exceeds size limit.");
                jsonIndex = i;
            }
            else if (lower.endsWith (".wav") || lower.endsWith (".aif") || lower.endsWith (".aiff") || lower.endsWith (".flac"))
            {
                sampleEntries.push_back (i);
            }
        }
        if (jsonIndex < 0)
            return core::Result::failure ("Missing instrument.json inside .msinstrument package.");

        std::unique_ptr<juce::InputStream> jStream (zip.createStreamForEntry (jsonIndex));
        if (jStream == nullptr)
            return core::Result::failure ("Could not read instrument.json.");
        juce::MemoryBlock jBlock;
        const auto jBytes = jStream->readIntoMemoryBlock (jBlock, static_cast<std::ptrdiff_t> (limits.maxJsonBytes));
        const auto parsed = juce::JSON::parse (juce::String::fromUTF8 (static_cast<const char*> (jBlock.getData()), static_cast<int> (jBytes)));
        if (! parsed.isObject() || parsed.getProperty ("format", {}).toString() != "msinstrument")
            return core::Result::failure ("Invalid instrument.json format.");

        if (! mediaExtractFolder.createDirectory())
            return core::Result::failure ("Cannot create extract folder: " + mediaExtractFolder.getFullPathName().toStdString());

        std::map<std::string, std::string> extractedByEntry;
        for (const int idx : sampleEntries)
        {
            const auto* e = zip.getEntry (idx);
            const auto norm = e->filename.replaceCharacter ('\\', '/');
            const auto dest = mediaExtractFolder.getChildFile (norm);
            if (! dest.isAChildOf (mediaExtractFolder))
                return core::Result::failure ("Path escape blocked while unpacking .msinstrument.");
            (void) dest.getParentDirectory().createDirectory();
            std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (idx));
            juce::FileOutputStream out (dest);
            if (in == nullptr || ! out.openedOk() || out.writeFromInputStream (*in, -1) < 0)
                return core::Result::failure ("Could not unpack sample: " + norm.toStdString());
            extractedByEntry[norm.toStdString()] = dest.getFullPathName().toStdString();
        }

        auto resolve = [&extractedByEntry] (const juce::var& v) -> std::string
        {
            const auto key = v.toString().replaceCharacter ('\\', '/').toStdString();
            const auto it = extractedByEntry.find (key);
            return it != extractedByEntry.end() ? it->second : std::string();
        };

        outName = parsed.getProperty ("name", "Playable Instrument").toString().toStdString();
        model::SamplerSettings sm;
        sm.file = resolve (parsed.getProperty ("file", {}));
        sm.rootKey = std::clamp (static_cast<int> (parsed.getProperty ("rootKey", 60)), 0, 127);
        sm.pitch = static_cast<float> (std::clamp (static_cast<double> (parsed.getProperty ("pitch", 0.0)), -48.0, 48.0));
        sm.attack = static_cast<float> (std::clamp (static_cast<double> (parsed.getProperty ("attack", 0.0)), 0.0, 10.0));
        sm.decay = static_cast<float> (std::clamp (static_cast<double> (parsed.getProperty ("decay", 0.0)), 0.0, 10.0));
        sm.sustain = static_cast<float> (std::clamp (static_cast<double> (parsed.getProperty ("sustain", 1.0)), 0.0, 1.0));
        sm.release = static_cast<float> (std::clamp (static_cast<double> (parsed.getProperty ("release", 0.08)), 0.0, 10.0));
        sm.oneShot = static_cast<bool> (parsed.getProperty ("oneShot", false));
        sm.reverse = static_cast<bool> (parsed.getProperty ("reverse", false));
        sm.cutGroup = std::clamp (static_cast<int> (parsed.getProperty ("cutGroup", 0)), 0, model::SamplerSettings::maxCutGroup);

        if (const auto* zArr = parsed.getProperty ("zones", {}).getArray())
            for (const auto& zv : *zArr)
            {
                const auto resolved = resolve (zv.getProperty ("file", {}));
                if (resolved.empty())
                    continue;
                model::SamplerZone z;
                z.file = resolved;
                z.rootKey = std::clamp (static_cast<int> (zv.getProperty ("rootKey", 60)), 0, 127);
                z.lowKey = std::clamp (static_cast<int> (zv.getProperty ("lowKey", 0)), 0, 127);
                z.highKey = std::clamp (static_cast<int> (zv.getProperty ("highKey", 127)), z.lowKey, 127);
                z.lowVelocity = std::clamp (static_cast<int> (zv.getProperty ("lowVel", 1)), 1, 127);
                z.highVelocity = std::clamp (static_cast<int> (zv.getProperty ("highVel", 127)), z.lowVelocity, 127);
                z.roundRobinGroup = std::clamp (static_cast<int> (zv.getProperty ("rrGroup", 0)), 0, 64);
                z.releaseTrigger = static_cast<bool> (zv.getProperty ("releaseTrigger", false));
                z.gainDb = static_cast<float> (std::clamp (static_cast<double> (zv.getProperty ("gainDb", 0.0)), -24.0, 12.0));
                z.tuneCents = static_cast<float> (std::clamp (static_cast<double> (zv.getProperty ("tuneCents", 0.0)), -100.0, 100.0));
                sm.zones.push_back (std::move (z));
            }
        if (sm.file.empty() && ! sm.zones.empty())
            sm.file = sm.zones.front().file;
        outSettings = std::move (sm);
        return core::Result::success();
    }
}
