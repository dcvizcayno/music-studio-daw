#include "Studio.h"

#include <ms/engine/ParamRanges.h>

#include <ms/model/AutomationClips.h>
#include "views/AutomationUi.h"
#include "AppLog.h"

#include <ms/engine/SoundFonts.h>

#include "Export.h"
#include "Video.h"
#include "MidiExport.h"
#include "MidiImport.h"
#include "ProjectFile.h"

#include <ms/engine/TrackFreeze.h>
#include <ms/model/Arrangements.h>
#include <ms/model/Patterns.h>
#include <ms/model/Rack.h>
#include <ms/model/Takes.h>
#include <ms/model/Routing.h>
#include <ms/model/Analysis.h>

#include <ms/core/Paths.h>

#include <algorithm>
#include <utility>
#include <cmath>

namespace ms::app
{
    juce::File Studio::findGeneralMidiSoundFont()
    {
        if (const auto env = juce::SystemStats::getEnvironmentVariable ("MS_SOUNDFONT", {}); env.isNotEmpty())
            if (const juce::File f (env); f.existsAsFile())
                return f;

        const auto name = juce::String ("GeneralUser-GS.sf2");
       #if JUCE_MAC
        const auto bundled = juce::File::getSpecialLocation (juce::File::currentApplicationFile)
                                 .getChildFile ("Contents/Resources/Sounds").getChildFile (name);
       #else
        const auto bundled = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                 .getParentDirectory().getChildFile ("Sounds").getChildFile (name);
       #endif
        if (bundled.existsAsFile())
            return bundled;

        // Any SoundFont the user placed in Music/Music Studio/Sounds.
        auto found = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                         .getChildFile ("Music Studio/Sounds").findChildFiles (juce::File::findFiles, false, "*.sf2");
        std::sort (found.begin(), found.end());
        return found.isEmpty() ? juce::File() : found.getFirst();
    }

    Studio::Studio()
    {
        if (const auto gm = findGeneralMidiSoundFont(); gm.existsAsFile())
            engine::setDefaultSoundFont (gm.getFullPathName().toStdString());

        // Up to 8 outputs: pairs 2 to 4 carry channels routed straight to the device (ADR-0043).
        // Up to 8 inputs, so each track can record its own input (ADR-0047).
        // The device chosen in Setup > Audio, and the other Setup choices, from the user's settings.
        // (Read only here; the main window owns the file and writes it.)
        std::unique_ptr<juce::XmlElement> savedDevice;
        {
            juce::PropertiesFile settings (setup::appSettingsOptions());
            savedDevice = settings.getXmlValue (setup::key::audioDevice);
            userFolders = setup::loadFolders (settings);
            audio.setMidiInputPlays (settings.getBoolValue (setup::key::midiInputPlays, true));
            if (settings.getBoolValue (setup::key::midi2Input, false))
                (void) audio.setMidi2Input (true);
            audio.projectPlayer().setResampling (dsp::resamplingFromIndex (settings.getIntValue (setup::key::resampling, 1)));
            loggerSettings.on = settings.getBoolValue (setup::key::audioLogOn, true);
            loggerSettings.minutes = setup::validLogMinutes (settings.getIntValue (setup::key::audioLogMinutes, 2));
            loggerSettings.beforeEffects = settings.getBoolValue (setup::key::audioLogBeforeEffects, true);
            // P3-F01: Retrospective input history ALWAYS starts OFF; only preferred duration/channel are loaded.
            inputHistoryConfig.enabled = false;
            inputHistoryConfig.seconds = std::clamp (settings.getIntValue (setup::key::inputHistorySeconds, 60), 30, 300);
            inputHistoryConfig.firstInput = std::max (0, settings.getIntValue (setup::key::inputHistoryFirst, 0));
            inputHistoryConfig.numChannels = std::clamp (settings.getIntValue (setup::key::inputHistoryChannels, 1), 1, 2);
            // P2-1: Per-machine isolated Control Room / Monitor Bus settings (ADR-0175).
            if (const auto crJson = settings.getValue (setup::key::controlRoomJson); crJson.isNotEmpty())
            {
                const auto parsed = juce::JSON::parse (crJson);
                if (auto* obj = parsed.getDynamicObject())
                {
                    auto num = [obj] (const char* k, float def) -> float
                    {
                        const auto v = obj->getProperty (k);
                        return (v.isInt() || v.isInt64() || v.isDouble()) ? static_cast<float> (static_cast<double> (v)) : def;
                    };
                    auto flg = [obj] (const char* k, bool def) -> bool
                    {
                        const auto v = obj->getProperty (k);
                        return v.isBool() ? static_cast<bool> (v) : def;
                    };
                    auto idx = [obj] (const char* k, int def) -> int
                    {
                        const auto v = obj->getProperty (k);
                        return (v.isInt() || v.isInt64() || v.isDouble()) ? static_cast<int> (v) : def;
                    };
                    controlRoomConfig.enabled = flg ("enabled", false);
                    controlRoomConfig.monitorLevelDb = num ("monitorLevelDb", 0.0f);
                    controlRoomConfig.dim = flg ("dim", false);
                    controlRoomConfig.dimDb = num ("dimDb", -20.0f);
                    controlRoomConfig.mute = flg ("mute", false);
                    controlRoomConfig.mono = flg ("mono", false);
                    controlRoomConfig.swapLR = flg ("swapLR", false);
                    controlRoomConfig.invertLeft = flg ("invertLeft", false);
                    controlRoomConfig.activeSpeaker = std::clamp (idx ("activeSpeaker", 0), 0, 2);
                    for (int i = 0; i < 3; ++i)
                    {
                        const auto pKey = "spkPair" + std::to_string (i);
                        const auto tKey = "spkTrim" + std::to_string (i);
                        controlRoomConfig.speakers[static_cast<size_t> (i)].outputPair = std::max (0, idx (pKey.c_str(), i));
                        controlRoomConfig.speakers[static_cast<size_t> (i)].trimDb = num (tKey.c_str(), 0.0f);
                    }
                    controlRoomConfig.roomEqEnabled = flg ("roomEqEnabled", false);
                    controlRoomConfig.lowFreqHz = num ("lowFreqHz", 100.0f);
                    controlRoomConfig.lowGainDb = num ("lowGainDb", 0.0f);
                    controlRoomConfig.midFreqHz = num ("midFreqHz", 600.0f);
                    controlRoomConfig.midQ = num ("midQ", 1.0f);
                    controlRoomConfig.midGainDb = num ("midGainDb", 0.0f);
                    controlRoomConfig.highFreqHz = num ("highFreqHz", 8000.0f);
                    controlRoomConfig.highGainDb = num ("highGainDb", 0.0f);
                    controlRoomConfig.cueEnabled = flg ("cueEnabled", false);
                    controlRoomConfig.cueOutputPair = std::max (1, idx ("cueOutputPair", 1));
                    controlRoomConfig.cueLevelDb = num ("cueLevelDb", 0.0f);
                    controlRoomConfig.cueDim = flg ("cueDim", false);
                }
            }
            audio.engineProcessor().setControlRoom (controlRoomConfig);
            // Monitor-only Mr Translate per-machine preferences (ADR-0200). Live source & Active never persist.
            if (const auto trJson = settings.getValue (setup::key::mrTranslateJson); trJson.isNotEmpty())
                translatePrefs = parseTranslatePreferences (trJson);
        }
        if (audio.openSavedDevice (8, 8, savedDevice.get()).failed() && audio.openDefaultDevice (2, 8).failed())
        {
            // No input (or no device at all): try output only, so playback still works.
            if (const auto outputOnly = audio.openDefaultDevice (0, 8); outputOnly.failed())
                deviceError = juce::String::fromUTF8 (outputOnly.message().c_str());
        }

        if (const auto r = plugins.load (engine::PluginCatalog::defaultCacheFile()); r.failed())
            applog::write ("Plugin cache: " + r.getErrorMessage());
        if (const auto r = policy.load (engine::PluginPolicy::defaultPolicyFile()); r.failed())
            applog::write ("Plugin policy: " + r.getErrorMessage());
        applyPluginLoadPolicy();
        library = browser::Library::load (browserLibraryFile());
        samples = sampleLibrary::Library::load (sampleLibraryFile());
        previewFormats.registerBasicFormats();

        song = model::Project::createDemo();
        attachToSong();
        validateSelection();
        pushToEngine();
        startTimerHz (30);
    }

    /** Counts chord moves in the songs folder on a worker thread (ADR-0073). */
    class Studio::ChordIndexJob final : public juce::Thread, private juce::AsyncUpdater
    {
    public:
        ChordIndexJob (Studio& s, juce::File folder, juce::File cache)
            : juce::Thread ("Chord index"), studio (s), songs (std::move (folder)), cacheFile (std::move (cache))
        {
            startThread (juce::Thread::Priority::low);
        }

        ~ChordIndexJob() override
        {
            cancelPendingUpdate();
            stopThread (4000);
        }

        void run() override
        {
            auto index = chordlib::buildIndex (songs, cacheFile, [this] { return threadShouldExit(); });
            if (threadShouldExit())
                return;
            {
                const juce::ScopedLock lock (resultLock);
                result = std::move (index);
            }
            triggerAsyncUpdate();
        }

    private:
        void handleAsyncUpdate() override
        {
            chordlib::Index index;
            {
                const juce::ScopedLock lock (resultLock);
                index = std::move (result);
            }
            studio.chordIndexFinished (std::move (index));   // may delete this job: nothing after it
        }

        Studio& studio;
        const juce::File songs, cacheFile;
        juce::CriticalSection resultLock;
        chordlib::Index result;
    };

    /** Background polyphonic tempo refitter (P2-4, ADR-0178): stretches uncached tempo-matched
        audio clips off the message thread with cooperative cancellation and monotonic generation
        guarding so tempo drags never block the UI. */
    class Studio::TempoRefitJob final : public juce::Thread, private juce::AsyncUpdater
    {
    public:
        TempoRefitJob (Studio& s, std::uint64_t gen, std::vector<TempoRefitTask> work, juce::File editsFolder)
            : juce::Thread ("Tempo refit"), studio (s), generation (gen), tasks (std::move (work)), folder (std::move (editsFolder))
        {
            startThread (juce::Thread::Priority::normal);
        }

        ~TempoRefitJob() override
        {
            cancelFlag.store (true, std::memory_order_relaxed);
            cancelPendingUpdate();
            signalThreadShouldExit();
            stopThread (5000);
        }

        void run() override
        {
            std::vector<TempoRefitOutcome> out;
            out.reserve (tasks.size());
            for (auto& task : tasks)
            {
                if (threadShouldExit() || cancelFlag.load (std::memory_order_relaxed))
                    return;
                TempoRefitOutcome o;
                o.clipId = task.clipId;
                o.tempoSourceFile = task.clipCopy.tempoSourceFile;
                o.sourceBpm = task.clipCopy.sourceBpm;
                if (const auto r = fitClipTempo (task.clipCopy, task.targetBpm, folder, &cancelFlag); r.failed())
                    o.error = r.message();
                else
                {
                    o.audioFile = task.clipCopy.audioFile;
                    o.audioOffsetSeconds = task.clipCopy.audioOffsetSeconds;
                    o.fittedBpm = task.clipCopy.fittedBpm;
                }
                if (threadShouldExit() || cancelFlag.load (std::memory_order_relaxed))
                    return;
                out.push_back (std::move (o));
            }
            {
                const juce::ScopedLock lock (resultLock);
                outcomes = std::move (out);
                completed = true;
            }
            triggerAsyncUpdate();
        }

        void waitAndFlush()
        {
            waitForThreadToExit (15000);
            cancelPendingUpdate();
            deliver();
        }

    private:
        void handleAsyncUpdate() override { deliver(); }

        void deliver()
        {
            std::vector<TempoRefitOutcome> ready;
            {
                const juce::ScopedLock lock (resultLock);
                if (! completed)
                    return;
                completed = false;
                ready = std::move (outcomes);
            }
            studio.applyTempoRefitOutcomes (generation, std::move (ready));
        }

        Studio& studio;
        const std::uint64_t generation;
        std::vector<TempoRefitTask> tasks;
        const juce::File folder;
        std::atomic<bool> cancelFlag { false };
        juce::CriticalSection resultLock;
        std::vector<TempoRefitOutcome> outcomes;
        bool completed = false;
    };

    namespace
    {
        constexpr const char* countYourSongsKey = "countYourSongs";
        juce::File progressionsFile() { return setup::appSettingsOptions().getDefaultFile().getSiblingFile ("progressions.json"); }
        juce::File chordIndexFile() { return setup::appSettingsOptions().getDefaultFile().getSiblingFile ("chord-index.json"); }
    }

    const model::harmony::PairCounts* Studio::yourChordMoves() const noexcept
    {
        return chordIndex ? &chordIndex->counts : nullptr;
    }

    juce::String Studio::chordIndexStatus() const
    {
        if (chordIndexRunning)
            return "Counting your songs...";
        if (! chordIndex)
            return countYourSongs() ? "Your songs are not counted yet" : "Counting your songs is off";
        if (chordIndex->songs == 0)
            return "None of your songs has a chord lane yet";
        return "From " + juce::String (chordIndex->songs) + " of your songs";
    }

    bool Studio::countYourSongs() const
    {
        juce::PropertiesFile settings (setup::appSettingsOptions());
        return settings.getBoolValue (countYourSongsKey, true);
    }

    void Studio::setCountYourSongs (bool on)
    {
        {
            juce::PropertiesFile settings (setup::appSettingsOptions());
            settings.setValue (countYourSongsKey, on);
            (void) settings.saveIfNeeded();
        }
        if (on)
            refreshChordIndex();
        else
        {
            chordJob.reset();
            chordIndexRunning = false;
            chordIndex.reset();
            listeners.call ([] (Listener& l) { l.chordIdeasChanged(); });
        }
    }

    void Studio::refreshChordIndex()
    {
        if (chordIndexRunning || ! countYourSongs())
            return;
        chordIndexRunning = true;
        chordJob = std::make_unique<ChordIndexJob> (*this, userFolders.songs, chordIndexFile());
        listeners.call ([] (Listener& l) { l.chordIdeasChanged(); });
    }

    void Studio::chordIndexFinished (chordlib::Index index)
    {
        chordIndexRunning = false;
        chordIndex = std::move (index);
        listeners.call ([] (Listener& l) { l.chordIdeasChanged(); });
        // The job's thread has finished; it is released on the next count or at exit.
    }

    void Studio::setYourChordMoves (model::harmony::PairCounts counts, int songs)
    {
        chordJob.reset();
        chordIndexRunning = false;
        chordlib::Index index;
        index.counts = std::move (counts);
        index.songs = songs;
        chordIndex = std::move (index);
        listeners.call ([] (Listener& l) { l.chordIdeasChanged(); });
    }

    const std::vector<model::harmony::Progression>& Studio::savedProgressions()
    {
        if (! progressions)
            progressions = progressionsInMemory ? std::vector<model::harmony::Progression> {} : chordlib::loadProgressions (progressionsFile());
        return *progressions;
    }

    bool Studio::saveProgression (model::harmony::Progression p)
    {
        (void) savedProgressions();
        p.mine = true;
        progressions->insert (progressions->begin(), std::move (p));
        if (progressions->size() > chordlib::maxProgressions)
            progressions->resize (chordlib::maxProgressions);
        const bool ok = progressionsInMemory || chordlib::saveProgressions (progressionsFile(), *progressions);
        listeners.call ([] (Listener& l) { l.chordIdeasChanged(); });
        return ok;
    }

    bool Studio::deleteSavedProgression (std::size_t index)
    {
        (void) savedProgressions();
        if (index >= progressions->size())
            return false;
        progressions->erase (progressions->begin() + static_cast<std::ptrdiff_t> (index));
        const bool ok = progressionsInMemory || chordlib::saveProgressions (progressionsFile(), *progressions);
        listeners.call ([] (Listener& l) { l.chordIdeasChanged(); });
        return ok;
    }

    Studio::~Studio()
    {
        studioAlive->store (false);
        tempoRefitJob.reset();
        chordJob.reset();
        stopTimer();
        scanner.reset();
        if (retestThread != nullptr)
        {
            retestThread->signalThreadShouldExit();
            retestThread->stopThread (10000);
            retestThread.reset();
        }
        sampleScanner.reset();
        similarityJob.reset();
        disengageTranslate();
        if (isRecording())
            audio.stopRecording();
        audio.closeDevice();
        if (recovery != nullptr)
            recovery->discard();  // a clean exit: the user already chose to save or discard
    }

    // Video -----------------------------------------------------------------------------
    juce::String Studio::importVideo (const juce::File& file)
    {
        const auto tools = video::findTools();
        const auto info = video::probe (tools, file);
        if (! info.hasVideo)
            return info.error;
        checkpoint();
        model::VideoAttachment v;
        v.file = file.getFullPathName().toStdString();
        v.durationSeconds = info.duration;
        v.width = info.width;
        v.height = info.height;
        v.fps = info.fps;
        if (song.video)   // a replacement keeps where the old one started and what was shown
        {
            v.startSeconds = song.video->startSeconds;
            v.laneShown = song.video->laneShown;
            v.playerShown = song.video->playerShown;
        }
        song.video = v;
        changed();
        applog::write ("Video attached: " + file.getFileName() + " (" + juce::String (info.width) + "x" + juce::String (info.height)
                       + ", " + juce::String (info.fps, 2) + " fps, " + juce::String (info.duration, 2) + " s, " + info.codec + ")");
        return {};
    }

    void Studio::removeVideo()
    {
        if (! song.video)
            return;
        checkpoint();
        song.video.reset();
        changed();
    }

    void Studio::setVideoStart (double songSeconds)
    {
        if (! song.video || ! std::isfinite (songSeconds))
            return;
        checkpoint();
        song.video->startSeconds = std::clamp (songSeconds, -86400.0, 86400.0);
        changed();
    }

    void Studio::setVideoShown (bool lane, bool player)
    {
        if (! song.video || (song.video->laneShown == lane && song.video->playerShown == player))
            return;
        song.video->laneShown = lane;
        song.video->playerShown = player;
        changed();
    }

    // Plugins ---------------------------------------------------------------------------
    bool Studio::isPluginVisibleInPickers (const engine::PluginEntry& e) const
    {
        return e.usable() && policy.isVisibleInPickers (e.path, e.stableId);
    }

    engine::PluginLoadPolicy Studio::offlinePluginLoadPolicy() const
    {
        return policy.makeLoadPolicy (safeModeThirdParty, songTitle().toStdString());
    }

    void Studio::applyPluginLoadPolicy()
    {
        auto loadPolicy = policy.makeLoadPolicy (safeModeThirdParty, songTitle().toStdString());
        const auto markerFile = engine::PluginLoadMarker::defaultMarkerFile();
        loadPolicy.onBeforeStage = [markerFile] (const engine::PluginLoadTrace& trace)
        {
            engine::PendingPluginLoad pending;
            pending.path = juce::String::fromUTF8 (trace.path.c_str());
            pending.name = juce::String::fromUTF8 (trace.name.c_str());
            pending.stage = juce::String::fromUTF8 (trace.stage.c_str());
            pending.song = juce::String::fromUTF8 (trace.song.c_str());
            (void) engine::PluginLoadMarker::write (markerFile, pending);
        };
        loadPolicy.onAfterStage = [markerFile] { engine::PluginLoadMarker::clear (markerFile); };
        loadPolicy.onSandboxCrash = [this, alive = studioAlive] (const std::string& pluginPath, const std::string& reason)
        {
            juce::MessageManager::callAsync ([this, alive, pluginPath, reason]
            {
                if (! alive->load())
                    return;
                const auto path = juce::String::fromUTF8 (pluginPath.c_str());
                const auto detail = juce::String ("Isolated sandbox fault: ")
                                    + juce::String::fromUTF8 (reason.empty() ? "worker crashed or timed out" : reason.c_str());
                const auto* entry = plugins.find (path);
                const auto stableId = entry != nullptr ? entry->stableId : juce::String();
                applog::write ("Plugin sandbox fault: " + path + " (" + detail + ")");
                quarantinePlugin (path, engine::QuarantineReason::sandboxCrash, detail, stableId);
                setMessage ("Sandboxed plugin crashed and was quarantined safely: "
                            + juce::File (path).getFileNameWithoutExtension());
            });
        };
        audio.projectPlayer().setPluginLoadPolicy (std::move (loadPolicy));
    }

    void Studio::savePluginPolicy()
    {
        if (const auto r = policy.save (engine::PluginPolicy::defaultPolicyFile()); r.failed())
            applog::write ("Plugin policy: " + r.getErrorMessage());
    }

    juce::StringArray Studio::skippedThirdPartySlots() const
    {
        juce::StringArray out;
        auto describe = [this, &out] (const juce::String& where, const std::string& pathStr, const juce::String& fallbackName)
        {
            if (pathStr.empty())
                return;
            const auto path = juce::String::fromUTF8 (pathStr.c_str());
            const auto* entry = plugins.find (path);
            const auto stableId = entry != nullptr ? entry->stableId : juce::String();
            const auto name = entry != nullptr && entry->name.isNotEmpty() ? entry->name : fallbackName;
            juce::String why;
            if (policy.isQuarantined (path, stableId))      why = "quarantined";
            else if (policy.isDisabled (path, stableId))    why = "disabled";
            else if (safeModeThirdParty)                    why = "skipped in Safe Recovery Mode";
            else if (! juce::File (path).exists())          why = "missing on disk";
            if (why.isNotEmpty())
                out.add (where + ": " + name + " (" + why + ")");
        };
        for (const auto& inst : song.instruments)
            if (inst.kind == model::InstrumentKind::plugin)
                describe ("Rack (" + juce::String::fromUTF8 (inst.name.c_str()) + ")", inst.pluginPath,
                          juce::String::fromUTF8 (inst.name.c_str()));
        for (const auto& ch : song.mixer)
            for (const auto& fx : ch.effects)
                if (fx.isPlugin() && ! fx.bypassed)
                    describe (juce::String::fromUTF8 (ch.name.c_str()), fx.pluginPath,
                              juce::File (juce::String::fromUTF8 (fx.pluginPath.c_str())).getFileNameWithoutExtension());
        return out;
    }

    juce::StringArray Studio::retiredEffectSlots() const
    {
        juce::StringArray out;
        for (const auto& s : song.retiredNativeEffectSlots())
            out.add (juce::String::fromUTF8 (s.c_str()));
        return out;
    }

    void Studio::setSafeModeThirdParty (bool on)
    {
        if (safeModeThirdParty == on)
            return;
        if (on)
        {
            syncPluginStates();
            listeners.call ([] (Listener& l) { l.beforePluginsUnload(); });
        }
        safeModeThirdParty = on;
        applyPluginLoadPolicy();
        pushToEngine();
        setMessage (on ? "Safe Recovery Mode active: third-party plugins are bypassed; saved settings are preserved."
                       : "Third-party plugins re-enabled (quarantined and disabled plugins remain blocked).");
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        listeners.call ([] (Listener& l) { l.projectChanged(); });
    }

    void Studio::setSandboxThirdParty (bool on)
    {
        if (policy.sandboxThirdParty == on)
            return;
        syncPluginStates();
        listeners.call ([] (Listener& l) { l.beforePluginsUnload(); });
        policy.sandboxThirdParty = on;
        savePluginPolicy();
        applyPluginLoadPolicy();
        audio.projectPlayer().forgetRuntimes();
        pushToEngine();
        setMessage (on ? "Third-party plugin sandbox enabled: external plugins now run in isolated worker processes."
                       : "Third-party plugin sandbox disabled: external plugins now run in-process.");
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        listeners.call ([] (Listener& l) { l.projectChanged(); });
    }

    std::optional<engine::PendingPluginLoad> Studio::checkPendingCrashMarker()
    {
        const auto markerFile = engine::PluginLoadMarker::defaultMarkerFile();
        auto pending = engine::PluginLoadMarker::read (markerFile);
        engine::PluginLoadMarker::clear (markerFile);
        if (! pending)
            return std::nullopt;

        const auto* entry = plugins.find (pending->path);
        const auto stableId = entry != nullptr ? entry->stableId : juce::String();
        juce::int64 size = 0, modified = 0;
        const juce::File f (pending->path);
        if (f.exists())
            engine::PluginCatalog::stampOf (f, size, modified);
        const auto detail = engine::quarantineReasonLabel (pending->quarantineReason())
                            + (pending->song.isNotEmpty() ? " in \"" + pending->song + "\"" : juce::String())
                            + " (detected from load marker on restart).";
        policy.quarantine (pending->path, pending->quarantineReason(), detail, stableId, modified, size);
        savePluginPolicy();
        applyPluginLoadPolicy();
        applog::write ("Auto-quarantined after host crash: " + pending->path + " (" + pending->stage + ")");
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        return pending;
    }

    void Studio::setPluginHidden (const juce::String& path, bool on, const juce::String& stableId)
    {
        if (! policy.setHidden (path, on, stableId))
            return;
        savePluginPolicy();
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
    }

    void Studio::setPluginDisabled (const juce::String& path, bool on, const juce::String& stableId)
    {
        if (on)
        {
            syncPluginStates();
            listeners.call ([] (Listener& l) { l.beforePluginsUnload(); });
        }
        if (! policy.setDisabled (path, on, stableId))
            return;
        savePluginPolicy();
        applyPluginLoadPolicy();
        pushToEngine();
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        listeners.call ([] (Listener& l) { l.projectChanged(); });
    }

    void Studio::quarantinePlugin (const juce::String& path, engine::QuarantineReason reason, const juce::String& detail,
                                   const juce::String& stableId)
    {
        syncPluginStates();
        listeners.call ([] (Listener& l) { l.beforePluginsUnload(); });
        juce::int64 size = 0, modified = 0;
        if (const juce::File f (path); f.exists())
            engine::PluginCatalog::stampOf (f, size, modified);
        policy.quarantine (path, reason, detail, stableId, modified, size);
        savePluginPolicy();
        applyPluginLoadPolicy();
        pushToEngine();
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        listeners.call ([] (Listener& l) { l.projectChanged(); });
    }

    void Studio::restoreQuarantinedPlugin (const juce::String& path, const juce::String& stableId)
    {
        if (! policy.clearQuarantine (path, stableId))
            return;
        savePluginPolicy();
        applyPluginLoadPolicy();
        pushToEngine();
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        listeners.call ([] (Listener& l) { l.projectChanged(); });
    }

    void Studio::addPluginCollection (const juce::String& name)
    {
        if (! policy.addCollection (name))
            return;
        savePluginPolicy();
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
    }

    void Studio::renamePluginCollection (const juce::String& oldName, const juce::String& newName)
    {
        if (! policy.renameCollection (oldName, newName))
            return;
        savePluginPolicy();
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
    }

    void Studio::removePluginCollection (const juce::String& name)
    {
        if (! policy.removeCollection (name))
            return;
        savePluginPolicy();
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
    }

    void Studio::setPluginInCollection (const juce::String& path, const juce::String& collectionName, bool on, const juce::String& stableId)
    {
        if (! policy.setInCollection (path, collectionName, on, stableId))
            return;
        savePluginPolicy();
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
    }

    void Studio::resetPluginCache()
    {
        stopPluginScan();
        plugins.clear();
        const auto cache = engine::PluginCatalog::defaultCacheFile();
        if (cache.existsAsFile())
            (void) cache.deleteFile();
        setMessage ("Cleared the plugin scan cache. Stars, collections, hidden/disabled flags and quarantine were kept.");
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
    }

    void Studio::scanPlugins (bool everything)
    {
        startPluginScan (pluginFolders(), everything, false);
    }

    void Studio::scanPluginFolder (const juce::File& folder, bool everything)
    {
        if (! folder.isDirectory())
        {
            setMessage ("Folder is not available: " + folder.getFullPathName());
            return;
        }
        startPluginScan ({ folder }, everything, true);
    }

    void Studio::startPluginScan (juce::Array<juce::File> roots, bool everything, bool partialRootsOnly)
    {
        if (scanner != nullptr)
        {
            // One scan at a time: run this one again when the current one ends.
            scanAgain = true;
            scanAgainEverything = scanAgainEverything || everything;
            return;
        }
        const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        const auto probe = [exe] (const juce::File& f)
        {
            return engine::probePluginInChild ({ exe.getFullPathName(), "--probe-plugin", f.getFullPathName() }, f);
        };
        const auto scanEpoch = catalogRemovalEpoch;
        removedSinceLastScan.clear();
        engine::PluginScanner::Callbacks cb;
        cb.progress = [this] (int done, int total, const juce::String& name)
        {
            scanStatus = "Scanning " + juce::String (done + 1) + " of " + juce::String (total) + ": " + name;
            listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        };
        cb.found = [this, scanEpoch] (engine::PluginEntry e)
        {
            if (e.outcome == engine::ProbeOutcome::cancelled)
                return;
            // Prevent stale callbacks from reintroducing an item removed after this scan began.
            const auto normKey = engine::normalizePluginPathKey (e.path);
            if (scanEpoch != catalogRemovalEpoch && removedSinceLastScan.count (normKey) > 0)
                return;
            if (! e.usable())
                applog::write ("Plugin scan: " + e.path + " [" + engine::probeOutcomeToString (e.outcome) + "]: " + e.error);
            if (e.shouldAutoQuarantine())
            {
                const auto reason = e.outcome == engine::ProbeOutcome::timeout ? engine::QuarantineReason::probeTimeout
                                                                               : engine::QuarantineReason::probeCrash;
                policy.quarantine (e.path, reason, e.error, e.stableId, e.modified, e.fileSize);
                savePluginPolicy();
                applyPluginLoadPolicy();
            }
            // If a previously catalog-removed file was restored on disk and rediscovered, surface it again
            // while strictly preserving any existing disabled or quarantined blocks!
            if (policy.isRemovedFromCatalog (e.path, e.stableId))
            {
                policy.setRemovedFromCatalog (e.path, false, e.stableId);
                savePluginPolicy();
            }
            plugins.put (std::move (e));
            listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        };
        cb.finishedDetailed = [this, partialRootsOnly] (engine::ScanDiscoveryResult discovery, bool cancelled)
        {
            if (! partialRootsOnly)
            {
                lastScanRoots = discovery.roots;
                scanTruncated = discovery.truncated;
            }
            if (! cancelled)
                plugins.reconcilePresence (discovery, partialRootsOnly);
            if (const auto r = plugins.save (engine::PluginCatalog::defaultCacheFile()); r.failed())
                applog::write ("Plugin cache: " + r.getErrorMessage());
            scanStatus.clear();
            scanner.reset();   // safe here: the callbacks outlive it, and its thread has posted its last message
            if (scanAgain)
            {
                const auto all = scanAgainEverything;
                scanAgain = scanAgainEverything = false;
                scanPlugins (all);
            }
            listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        };
        scanStatus = "Looking for plugins...";
        scanner = std::make_unique<engine::PluginScanner> (std::move (roots), plugins, everything, probe, std::move (cb));
        scanner->start();
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
    }

    void Studio::retestPluginInIsolation (const juce::File& file)
    {
        if (retestRunning.exchange (true))
            return;
        if (retestThread != nullptr)
        {
            retestThread->stopThread (2000);
            retestThread.reset();
        }
        const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        scanStatus = "Testing " + file.getFileName() + " in isolation...";
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });

        struct RetestWorker final : juce::Thread
        {
            Studio& studio;
            std::shared_ptr<std::atomic<bool>> alive;
            juce::File exeFile, pluginFile;

            RetestWorker (Studio& s, std::shared_ptr<std::atomic<bool>> a, juce::File e, juce::File p)
                : juce::Thread ("Plugin retest"), studio (s), alive (std::move (a)), exeFile (std::move (e)), pluginFile (std::move (p)) {}

            void run() override
            {
                auto entry = engine::probePluginInChild ({ exeFile.getFullPathName(), "--probe-plugin", pluginFile.getFullPathName() }, pluginFile);
                juce::MessageManager::callAsync ([&s = studio, flag = alive, entry = std::move (entry)]() mutable
                {
                    if (! flag->load())
                        return;
                    s.retestRunning.store (false);
                    s.scanStatus.clear();
                    if (entry.outcome != engine::ProbeOutcome::cancelled)
                    {
                        if (entry.outcome == engine::ProbeOutcome::ok)
                        {
                            s.policy.clearQuarantine (entry.path, entry.stableId);
                            s.savePluginPolicy();
                            s.applyPluginLoadPolicy();
                            s.setMessage (entry.name + " passed isolated validation and is Ready.");
                        }
                        else if (entry.shouldAutoQuarantine())
                        {
                            const auto reason = entry.outcome == engine::ProbeOutcome::timeout ? engine::QuarantineReason::probeTimeout
                                                                                               : engine::QuarantineReason::probeCrash;
                            s.policy.quarantine (entry.path, reason, entry.error, entry.stableId, entry.modified, entry.fileSize);
                            s.savePluginPolicy();
                            s.applyPluginLoadPolicy();
                            s.setMessage (entry.name + " failed isolated retest and stays quarantined: " + entry.error);
                        }
                        else
                        {
                            s.setMessage (entry.name + " could not be validated: " + entry.error);
                        }
                        s.plugins.put (std::move (entry));
                        (void) s.plugins.save (engine::PluginCatalog::defaultCacheFile());
                        s.pushToEngine();
                    }
                    s.listeners.call ([] (Studio::Listener& l) { l.pluginsChanged(); });
                });
            }
        };

        retestThread = std::make_unique<RetestWorker> (*this, studioAlive, exe, file);
        retestThread->startThread();
    }

    void Studio::stopPluginScan()
    {
        if (scanner != nullptr)
            scanner->cancel();
        if (retestThread != nullptr)
            retestThread->signalThreadShouldExit();
    }

    engine::PluginRemovalBusyState Studio::pluginRemovalBusyStateFor (const juce::String& path) const
    {
        engine::PluginRemovalBusyState busy;
        busy.scanning = (scanner != nullptr);
        busy.retesting = retestRunning.load();
        busy.playing = isPlaying();
        busy.recording = isRecording();
        busy.exporting = isRenderingOrFreezing();
        busy.freezing = isRenderingOrFreezing();

        const auto targetKey = engine::normalizePluginPathKey (path);
        if (targetKey.isEmpty())
            return busy;

        if (isPluginEditorOpen)
            busy.hasOpenEditor = isPluginEditorOpen (targetKey);

        const auto& playerRef = audio.projectPlayer();
        for (const auto& inst : song.instruments)
        {
            if (inst.kind != model::InstrumentKind::plugin || inst.pluginPath.empty())
                continue;
            const auto instKey = engine::normalizePluginPathKey (juce::String::fromUTF8 (inst.pluginPath.c_str()));
            if (instKey == targetKey)
            {
                engine::SongSlotRef ref;
                ref.location = "Rack (" + juce::String::fromUTF8 (inst.name.c_str()) + ")";
                ref.activelyLoaded = (playerRef.instrumentPlugin (inst.id) != nullptr);
                busy.songSlots.push_back (std::move (ref));
            }
        }
        for (size_t chIdx = 0; chIdx < song.mixer.size(); ++chIdx)
        {
            const auto& ch = song.mixer[chIdx];
            for (size_t slotIdx = 0; slotIdx < ch.effects.size(); ++slotIdx)
            {
                const auto& fx = ch.effects[slotIdx];
                if (! fx.isPlugin() || fx.pluginPath.empty())
                    continue;
                const auto fxKey = engine::normalizePluginPathKey (juce::String::fromUTF8 (fx.pluginPath.c_str()));
                if (fxKey == targetKey)
                {
                    engine::SongSlotRef ref;
                    const auto chName = ch.name.empty() ? ("Channel " + std::to_string (chIdx)) : ch.name;
                    ref.location = juce::String::fromUTF8 (chName.c_str()) + ", Slot " + juce::String (static_cast<int> (slotIdx + 1));
                    ref.activelyLoaded = (playerRef.effectPlugin (fx.id) != nullptr);
                    ref.bypassed = fx.bypassed;
                    busy.songSlots.push_back (std::move (ref));
                }
            }
        }
        return busy;
    }

    engine::PluginRemovalEligibility Studio::evaluatePluginRemoval (const juce::String& path, const juce::String& stableId) const
    {
        const auto* entry = plugins.find (path);
        const auto polEntry = policy.entryFor (path, stableId.isNotEmpty() ? stableId : (entry != nullptr ? entry->stableId : juce::String()));
        return engine::evaluatePluginRemovalEligibility (entry, polEntry, pluginFolders(), lastScanRoots, scanTruncated,
                                                         plugins, pluginRemovalBusyStateFor (path),
                                                         engine::PluginRemovalOsAdapter::platformDefault());
    }

    engine::PluginRemovalResult Studio::performPluginRemoval (engine::PluginRemovalAction action,
                                                              const engine::PluginRemovalEligibility& prechecked)
    {
        const auto busy = pluginRemovalBusyStateFor (prechecked.path);
        const auto saveCatalog = [this] { return plugins.save (engine::PluginCatalog::defaultCacheFile()); };
        const auto savePol = [this] { return policy.save (engine::PluginPolicy::defaultPolicyFile()); };

        auto res = engine::executePluginRemoval (action, prechecked, pluginFolders(), lastScanRoots, scanTruncated,
                                                 plugins, policy, busy, engine::PluginRemovalOsAdapter::platformDefault(),
                                                 saveCatalog, savePol);

        if (res.catalogUpdated || res.fileRemovedFromDisk)
        {
            ++catalogRemovalEpoch;
            removedSinceLastScan.insert (engine::normalizePluginPathKey (prechecked.path));
        }

        applyPluginLoadPolicy();
        applog::write ("Plugin removal [" + engine::removalActionName (action) + "] " + prechecked.path + " -> " + res.summary);
        setMessage (res.summary);
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        return res;
    }

    engine::UninstallReconcileReport Studio::reconcilePluginUninstall (const juce::StringArray& pathsToCheck)
    {
        const auto saveCatalog = [this] { return plugins.save (engine::PluginCatalog::defaultCacheFile()); };
        const auto savePol = [this] { return policy.save (engine::PluginPolicy::defaultPolicyFile()); };

        auto report = engine::reconcileAfterUninstall (pathsToCheck, pluginFolders(), plugins, policy,
                                                       engine::PluginRemovalOsAdapter::platformDefault(),
                                                       saveCatalog, savePol);
        if (report.catalogChanged)
        {
            ++catalogRemovalEpoch;
            for (const auto& item : report.items)
                if (item.state == engine::ReconcileState::confirmedAbsent)
                    removedSinceLastScan.insert (engine::normalizePluginPathKey (item.path));
        }
        applyPluginLoadPolicy();
        applog::write ("Plugin uninstall reconcile: " + report.summary);
        setMessage (report.summary);
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        return report;
    }

    bool Studio::refreshPluginCatalogPersistence()
    {
        const auto r = plugins.save (engine::PluginCatalog::defaultCacheFile());
        if (r.failed())
        {
            setMessage ("Could not save plugin catalog: " + r.getErrorMessage());
            return false;
        }
        setMessage ("Plugin catalog synced.");
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        return true;
    }

    // Autosave and recovery -------------------------------------------------------------
    void Studio::enableAutosave (juce::File folder)
    {
        recovery = std::make_unique<SessionRecovery> (std::move (folder));
        autosaveHasCopy = false;
        lastAutosaveCheck = juce::Time::getMillisecondCounter();
    }

    bool Studio::syncPluginStates()
    {
        if (audio.projectPlayer().capturePluginStates (song) == 0)
            return false;
        dirty = true;
        ++editCount;
        listeners.call ([] (Listener& l) { l.transportChanged(); });
        return true;
    }

    void Studio::autosaveNow()
    {
        lastAutosaveCheck = juce::Time::getMillisecondCounter();
        syncPluginStates();
        if (recovery == nullptr || ! dirty)
            return;
        if (autosaveHasCopy && autosavedEdit == editCount)
            return;

        if (const auto r = recovery->save (song, currentFile, songExtras()); r.ok())
        {
            autosavedEdit = editCount;
            autosaveHasCopy = true;
            listeners.call ([] (Listener& l) { l.transportChanged(); });
        }
        else
        {
            setMessage ("Autosave failed: " + juce::String::fromUTF8 (r.message().c_str()));
        }
    }

    juce::Time Studio::lastAutosave() const noexcept
    {
        return recovery != nullptr && autosaveHasCopy ? recovery->lastSaved() : juce::Time();
    }

    void Studio::clearAutosave()
    {
        if (recovery != nullptr)
            recovery->discard();
        autosaveHasCopy = false;
    }

    std::vector<SessionRecovery::Entry> Studio::recoverableSessions() const
    {
        return recovery != nullptr ? recovery->orphans() : std::vector<SessionRecovery::Entry> {};
    }

    core::Result Studio::recover (const SessionRecovery::Entry& e, bool safeWithoutThirdParty)
    {
        model::Project p;
        juce::var extras;
        auto result = SessionRecovery::restore (e, p, &extras);
        if (result.failed())
            return result;

        safeModeThirdParty = safeWithoutThirdParty;
        applyPluginLoadPolicy();
        replaceProject (std::move (p), extras["assistantChats"]);
        currentFile = e.original;
        dirty = true;  // the recovered work is not in any song file yet
        SessionRecovery::remove (e);
        autosaveNow();  // this session now owns the recovered work
        setMessage (safeWithoutThirdParty
                        ? "Recovered unsaved work in Safe Mode (third-party plugins bypassed, settings preserved). Save to keep it."
                        : "Recovered unsaved work from " + e.savedAt.formatted ("%d %b %Y, %H:%M") + ". Save to keep it.");
        listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        listeners.call ([] (Listener& l) { l.projectChanged(); });
        return result;
    }

    void Studio::discardRecovered (const SessionRecovery::Entry& e)
    {
        SessionRecovery::remove (e);
    }

    // Editing ------------------------------------------------------------------------
    void Studio::checkpoint()
    {
        undoStack.push_back (song);
        undoKinds.push_back (HistoryKind::audio);
        undoLabels.emplace_back();
        if (undoStack.size() > maxUndo)
        {
            undoStack.pop_front();
            ++undoDropped;
            undoKinds.pop_front();
            undoLabels.pop_front();
        }
        redoStack.clear();
        redoKinds.clear();
        redoLabels.clear();
    }

    void Studio::checkpointAt (model::Project before, size_t position)
    {
        if (position < undoDropped || position >= undoPosition())
        {
            checkpointFrom (std::move (before));
            return;
        }
        // Newer steps, and what can be redone after them, stay as they are.
        before.clearListeners();
        const auto at = static_cast<std::ptrdiff_t> (position - undoDropped);
        undoStack.insert (undoStack.begin() + at, std::move (before));
        undoKinds.insert (undoKinds.begin() + at, HistoryKind::audio);
        undoLabels.insert (undoLabels.begin() + at, std::string());
        if (undoStack.size() > maxUndo)
        {
            undoStack.pop_front();
            ++undoDropped;
            undoKinds.pop_front();
            undoLabels.pop_front();
        }
    }

    void Studio::checkpointFrom (model::Project before)
    {
        before.clearListeners();
        undoStack.push_back (std::move (before));
        undoKinds.push_back (HistoryKind::audio);
        undoLabels.emplace_back();
        if (undoStack.size() > maxUndo)
        {
            undoStack.pop_front();
            ++undoDropped;
            undoKinds.pop_front();
            undoLabels.pop_front();
        }
        redoStack.clear();
        redoKinds.clear();
        redoLabels.clear();
    }

    void Studio::commitRoutingLayout (model::Project before, const std::string& label)
    {
        before.clearListeners();
        if (model::routingLayoutsEqual (before, song) && model::differsOnlyInRoutingLayout (before, song))
            return;
        if (! model::differsOnlyInRoutingLayout (before, song))
        {
            checkpointFrom (std::move (before));
            changed();
            return;
        }
        undoStack.push_back (std::move (before));
        undoKinds.push_back (HistoryKind::routingLayout);
        undoLabels.push_back (label.empty() ? std::string ("Arrange routing layout") : label);
        if (undoStack.size() > maxUndo)
        {
            undoStack.pop_front();
            ++undoDropped;
            undoKinds.pop_front();
            undoLabels.pop_front();
        }
        redoStack.clear();
        redoKinds.clear();
        redoLabels.clear();
        dirty = true;
        ++editCount;
        listeners.call ([] (Listener& l) { l.routingLayoutChanged(); });
    }

    void Studio::updateRoutingViewState (const model::RoutingViewState& view)
    {
        if (song.routingView == view)
            return;
        song.routingView = view;
    }

    void Studio::setLiveSendLevel (int fromChannel, int toChannel, float level)
    {
        if (fromChannel <= 0 || fromChannel >= static_cast<int> (song.mixer.size())
            || toChannel <= 0 || toChannel >= static_cast<int> (song.mixer.size())
            || fromChannel == toChannel)
            return;
        auto& sends = song.mixer[static_cast<size_t> (fromChannel)].sends;
        auto it = std::find_if (sends.begin(), sends.end(), [toChannel] (const model::Send& s) { return s.target == toChannel; });
        if (it == sends.end())
            return;
        const float clamped = std::isfinite (level) ? std::clamp (level, 0.0f, model::Send::maxLevel) : 0.0f;
        if (std::abs (it->level - clamped) <= 1.0e-7f)
            return;
        it->level = clamped;
        dirty = true;
        ++editCount;
        if (it->muted)
        {
            listeners.call ([] (Listener& l) { l.routingLayoutChanged(); });
            return;
        }
        if (audio.projectPlayer().hasActiveSend (fromChannel, toChannel))
        {
            audio.projectPlayer().setLiveSendLevel (fromChannel, toChannel, clamped);
            listeners.call ([] (Listener& l) { l.routingLayoutChanged(); });
            return;
        }
        if (clamped > 0.0f)
        {
            // Structural transition from inactive/static-zero to active send: rebuild snapshot once.
            pushToEngine();
        }
        listeners.call ([] (Listener& l) { l.routingLayoutChanged(); });
    }

    engine::LevelReading Studio::readChannelPeak (int channel) const noexcept
    {
        return audio.projectPlayer().readChannelPeak (channel);
    }

    void Studio::attachToSong()
    {
        // Every model mutation (method or direct field edit followed by changed()) lands here.
        song.clearListeners();
        song.addListener ([this] { songChanged(); });
    }

    void Studio::changed()
    {
        song.changed();
    }

    void Studio::songChanged()
    {
        dirty = true;
        ++editCount;
        noteMissingKeys();
        validateSelection();
        refitTempoClips();
        pushToEngine();
        listeners.call ([] (Listener& l) { l.projectChanged(); });
    }

    void Studio::refitTempoClips()
    {
        const auto folder = audioEditsFolder();
        std::vector<TempoRefitTask> pending;
        for (auto& track : song.tracks)
            for (auto& clip : track.clips)
            {
                if (clip.kind != model::ClipKind::audio || clip.sourceBpm <= 0.0 || clip.tempoSourceFile.empty())
                    continue;
                const auto bpm = song.tempoAt (clip.startBeat);
                if (bpm <= 0.0 || (clip.fittedBpm > 0.0 && std::abs (clip.fittedBpm - bpm) < 1.0e-3))
                    continue;
                const auto factor = clip.sourceBpm / bpm;
                const auto target = tempoStretchTargetFile (clip, bpm, folder);
                if (std::abs (factor - 1.0) <= 1.0e-4 || target.existsAsFile())
                {
                    if (const auto r = fitClipTempo (clip, bpm, folder); r.failed())
                        setMessage ("Tempo match failed: " + juce::String::fromUTF8 (r.message().c_str()));
                }
                else
                {
                    pending.push_back ({ clip.id, clip, bpm });
                }
            }

        ++tempoRefitGeneration;
        tempoRefitJob.reset();
        if (pending.empty())
        {
            tempoRefitRunning = false;
            return;
        }

        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
        {
            for (const auto& task : pending)
                if (auto* clip = song.findClip (task.clipId))
                    if (const auto r = fitClipTempo (*clip, task.targetBpm, folder); r.failed())
                        setMessage ("Tempo match failed: " + juce::String::fromUTF8 (r.message().c_str()));
            tempoRefitRunning = false;
            return;
        }

        tempoRefitRunning = true;
        tempoRefitJob = std::make_unique<TempoRefitJob> (*this, tempoRefitGeneration, std::move (pending), folder);
    }

    void Studio::waitForTempoRefit()
    {
        if (tempoRefitJob != nullptr)
            tempoRefitJob->waitAndFlush();
    }

    void Studio::applyTempoRefitOutcomes (std::uint64_t gen, std::vector<TempoRefitOutcome> outcomes)
    {
        if (gen != tempoRefitGeneration)
            return;
        tempoRefitRunning = false;
        bool anyUpdated = false;
        for (const auto& o : outcomes)
        {
            if (! o.error.empty())
            {
                setMessage ("Tempo match failed: " + juce::String::fromUTF8 (o.error.c_str()));
                continue;
            }
            if (auto* clip = song.findClip (o.clipId))
            {
                if (clip->kind == model::ClipKind::audio && clip->tempoSourceFile == o.tempoSourceFile
                    && std::abs (clip->sourceBpm - o.sourceBpm) < 1.0e-6)
                {
                    clip->audioFile = o.audioFile;
                    clip->audioOffsetSeconds = o.audioOffsetSeconds;
                    clip->fittedBpm = o.fittedBpm;
                    anyUpdated = true;
                }
            }
        }
        if (anyUpdated)
        {
            pushToEngine();
            listeners.call ([] (Listener& l) { l.projectChanged(); });
        }
    }

    bool Studio::undo()
    {
        abandonPerformance();
        if (undoStack.empty())
            return false;
        const auto kind = undoKinds.empty() ? HistoryKind::audio : undoKinds.back();
        const auto label = undoLabels.empty() ? std::string {} : undoLabels.back();
        auto target = std::move (undoStack.back());
        undoStack.pop_back();
        if (! undoKinds.empty()) undoKinds.pop_back();
        if (! undoLabels.empty()) undoLabels.pop_back();

        auto previous = song;
        previous.clearListeners();
        target.clearListeners();
        const bool layoutOnly = kind == HistoryKind::routingLayout && model::differsOnlyInRoutingLayout (previous, target);

        redoStack.push_back (std::move (previous));
        redoKinds.push_back (kind);
        redoLabels.push_back (label);

        if (layoutOnly)
        {
            model::copyRoutingLayoutOnly (target, song, true);
            dirty = true;
            ++editCount;
            listeners.call ([] (Listener& l) { l.routingLayoutChanged(); });
            return true;
        }
        song = std::move (target);
        attachToSong();
        changed();
        return true;
    }

    Studio::PluginEffectResult Studio::addPluginEffect (int channel, const juce::String& pluginPath)
    {
        PluginEffectResult result;
        if (channel < 0 || channel >= static_cast<int> (song.mixer.size()))
        {
            result.message = "That mixer channel no longer exists.";
            return result;
        }
        const auto where = channel == 0 ? juce::String ("The master") : juce::String::fromUTF8 (song.mixer[static_cast<size_t> (channel)].name.c_str());
        const auto refuse = [&result] (const juce::String& name)
        {
            result.rejectedInstrument = true;
            result.message = name + " is an instrument. Mixer effect slots take effects only: add it in the Rack instead.";
            return result;
        };

        // Block disabled, quarantined, AAX, or Safe Recovery third-party inserts with clear feedback.
        const juce::File pluginFile (pluginPath);
        if (engine::isDetectedOnlyPluginFormat (pluginFile))
        {
            result.message = pluginFile.getFileName() + ": AAX hosting is unavailable in Mr Music Studio.";
            return result;
        }
        const auto* catalogEntry = plugins.find (pluginPath);
        const auto stableId = catalogEntry != nullptr ? catalogEntry->stableId : juce::String();
        if (safeModeThirdParty)
        {
            result.message = "Safe Recovery Mode is active. Re-enable third-party plugins in the top banner or Setup > Third-party plugins first.";
            return result;
        }
        if (policy.isQuarantined (pluginPath, stableId))
        {
            result.message = (catalogEntry != nullptr ? catalogEntry->name : pluginFile.getFileNameWithoutExtension())
                             + " is quarantined. Retest or restore it in Setup > Third-party plugins.";
            return result;
        }
        if (policy.isDisabled (pluginPath, stableId))
        {
            result.message = (catalogEntry != nullptr ? catalogEntry->name : pluginFile.getFileNameWithoutExtension())
                             + " is disabled in Setup > Third-party plugins.";
            return result;
        }

        // The scanned catalog already knows most plugins: refuse an instrument before loading it.
        if (catalogEntry != nullptr && catalogEntry->usable() && catalogEntry->isInstrument)
            return refuse (catalogEntry->name);

        if (static_cast<int> (song.mixer[static_cast<size_t> (channel)].effects.size()) >= model::MixerChannel::maxEffects)
        {
            result.message = where + " already holds " + juce::String (model::MixerChannel::maxEffects) + " effects.";
            return result;
        }

        // Checkpoint only once it worked, so a refused instrument leaves no undo step.
        auto before = song;
        const bool wasDirty = dirty;
        const auto id = song.addEffect (channel, "plugin", pluginPath.toStdString());   // pushes to the engine
        if (id == model::invalidId)
        {
            result.message = "The effect could not be added.";
            return result;
        }

        if (player().isInstrumentInEffectSlot (id))
        {
            auto& fx = song.mixer[static_cast<size_t> (channel)].effects;
            fx.erase (std::remove_if (fx.begin(), fx.end(), [id] (const model::Effect& e) { return e.id == id; }), fx.end());
            changed();
            dirty = wasDirty;
            const auto* entry = plugins.find (pluginPath);
            return refuse (entry != nullptr ? entry->name : juce::File (pluginPath).getFileNameWithoutExtension());
        }

        checkpointFrom (std::move (before));
        result.effect = id;
        if (player().effectPlugin (id) == nullptr)
        {
            const auto problems = player().problems();
            result.message = "Effect did not load" + (problems.empty() ? juce::String() : ": " + juce::String::fromUTF8 (problems.back().c_str()));
        }
        else
            result.message = "Added the effect to " + (channel == 0 ? juce::String ("the master") : where) + ".";
        return result;
    }

    bool Studio::redo()
    {
        abandonPerformance();
        if (redoStack.empty())
            return false;
        const auto kind = redoKinds.empty() ? HistoryKind::audio : redoKinds.back();
        const auto label = redoLabels.empty() ? std::string {} : redoLabels.back();
        auto target = std::move (redoStack.back());
        redoStack.pop_back();
        if (! redoKinds.empty()) redoKinds.pop_back();
        if (! redoLabels.empty()) redoLabels.pop_back();

        auto previous = song;
        previous.clearListeners();
        target.clearListeners();
        const bool layoutOnly = kind == HistoryKind::routingLayout && model::differsOnlyInRoutingLayout (previous, target);

        undoStack.push_back (std::move (previous));
        undoKinds.push_back (kind);
        undoLabels.push_back (label);

        if (layoutOnly)
        {
            model::copyRoutingLayoutOnly (target, song, true);
            dirty = true;
            ++editCount;
            listeners.call ([] (Listener& l) { l.routingLayoutChanged(); });
            return true;
        }
        song = std::move (target);
        attachToSong();
        changed();
        return true;
    }

    void Studio::pushToEngine()
    {
        if (patternPlay)
        {
            auto only = model::patterns::playOnly (song, patternSel);
            if (auto* p = only.findPattern (patternSel); patternRunningOn && p != nullptr)
            {
                p->lengthSteps = model::maxPatternSteps;   // nothing repeats until Stop
                only.tracks.front().clips.front().lengthBeats = only.loopEndBeat = p->lengthBeats();
            }
            audio.projectPlayer().setProject (only);
        }
        else
            audio.projectPlayer().setProject (song);
        audio.projectPlayer().setLiveInstrument (instrumentSel);
    }

    void Studio::validateSelection()
    {
        if (song.findPattern (patternSel) == nullptr)
            patternSel = song.patterns.empty() ? model::invalidId : song.patterns.front().id;
        if (song.findInstrument (instrumentSel) == nullptr)
        {
            instrumentSel = model::invalidId;
            // Prefer a melodic instrument so the piano roll opens on something playable.
            for (const auto& i : song.instruments)
                if (! model::isDrum (i.kind)) { instrumentSel = i.id; break; }
            if (instrumentSel == model::invalidId && ! song.instruments.empty())
                instrumentSel = song.instruments.front().id;
        }
        if (song.findTrack (trackSel) == nullptr)
            trackSel = song.tracks.empty() ? model::invalidId : song.tracks.front().id;
        if (song.findClip (clipSel) == nullptr)
            clipSel = model::invalidId;
    }

    // Selection ----------------------------------------------------------------------
    void Studio::selectPattern (model::Id id)
    {
        if (id == patternSel || song.findPattern (id) == nullptr)
            return;
        patternSel = id;
        if (patternPlay)
            pushToEngine();
        listeners.call ([] (Listener& l) { l.selectionChanged(); });
    }

    void Studio::setKeyLayout (keys::Layout l)
    {
        if (l == layout)
            return;
        layout = l;
        setMessage (juce::String ("Keys: ") + keys::layoutName (l));
        if (onAppSettingChanged)
            onAppSettingChanged();
        listeners.call ([] (Listener& li) { li.projectChanged(); });   // menus and tooltips show the new keys
    }

    void Studio::setPatternMode (bool on)
    {
        if (on == patternPlay)
            return;
        if (on && isRecording())
        {
            setMessage ("Finish recording before switching to Pattern mode");
            return;
        }
        if (! on && patternRecording)
            finishRecording();   // what was played so far goes into the pattern
        auto& p = audio.projectPlayer();
        if (on)
            songPlayheadBeforePattern = p.playheadBeat();
        patternPlay = on;
        pushToEngine();
        p.setPlayheadBeat (on ? 0.0 : songPlayheadBeforePattern);
        stoppedAtEnd = false;
        endWatchBeat = -1.0;
        const auto* pattern = song.findPattern (patternSel);
        setMessage (on ? "Pattern mode: Play loops " + (pattern != nullptr ? juce::String::fromUTF8 (pattern->name.c_str()) : juce::String ("the selected pattern"))
                       : juce::String ("Song mode: Play runs the arrangement"));
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    bool Studio::selectNeighbourPattern (int direction)
    {
        const auto id = model::patterns::neighbour (song, patternSel, direction);
        if (id == model::invalidId)
            return false;
        selectPattern (id);
        if (const auto* pattern = song.findPattern (id))
            setMessage ("Pattern: " + juce::String::fromUTF8 (pattern->name.c_str()));
        return true;
    }

    model::Id Studio::selectNextEmptyPattern()
    {
        const auto before = song;
        const auto count = song.patterns.size();
        const auto id = model::patterns::nextEmpty (song, patternSel);
        if (song.patterns.size() != count)
            checkpointFrom (before);   // only adding a pattern is an edit
        selectPattern (id);
        return id;
    }

    void Studio::selectInstrument (model::Id id)
    {
        if (id == instrumentSel || song.findInstrument (id) == nullptr)
            return;
        instrumentSel = id;
        audio.projectPlayer().setLiveInstrument (id);
        listeners.call ([] (Listener& l) { l.selectionChanged(); });
    }

    void Studio::selectChord (model::Id id)
    {
        if (id == chordSel)
            return;
        chordSel = id;
        listeners.call ([] (Listener& l) { l.selectionChanged(); });
    }

    void Studio::selectTrack (model::Id id)
    {
        if (id == trackSel)
            return;
        trackSel = id;
        listeners.call ([] (Listener& l) { l.selectionChanged(); });
    }

    bool Studio::copyClip (model::Id clipId)
    {
        if (const auto* clip = song.findClip (clipId))
        {
            clipboard = *clip;
            return true;
        }
        return false;
    }

    model::Id Studio::pasteClip (model::Id trackId, double beat)
    {
        auto* track = song.findTrack (trackId);
        if (! clipboard || track == nullptr)
            return model::invalidId;
        if (clipboard->kind == model::ClipKind::pattern && song.findPattern (clipboard->patternId) == nullptr)
        {
            setMessage ("The copied clip's pattern was deleted");
            return model::invalidId;
        }
        checkpoint();
        auto clip = *clipboard;
        clip.id = song.newId();
        clip.startBeat = std::max (0.0, beat);
        track->clips.push_back (clip);
        changed();
        selectClip (clip.id);
        return clip.id;
    }

    namespace
    {
        /** After an edit or bake writes a new file for a tempo-matched clip, that file (already
            at the fitted tempo) becomes the source, so later tempo changes keep the edit. */
        void keepTempoMatchAfterEdit (model::Clip& clip)
        {
            if (clip.sourceBpm <= 0.0)
                return;
            if (clip.fittedBpm > 0.0)
                clip.sourceBpm = clip.fittedBpm;
            clip.tempoSourceFile = clip.audioFile;
        }
    }

    int Studio::otherClipsUsingFile (model::Id clipId) const
    {
        const model::Clip* clip = nullptr;
        for (const auto& track : song.tracks)
            for (const auto& c : track.clips)
                if (c.id == clipId)
                    clip = &c;
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return 0;
        int count = 0;
        for (const auto& track : song.tracks)
            for (const auto& c : track.clips)
                if (c.id != clipId && c.kind == model::ClipKind::audio && c.audioFile == clip->audioFile)
                    ++count;
        return count;
    }

    core::Result Studio::editAudio (model::Id clipId, const AudioEditRequest& request, bool everyClipOfFile)
    {
        const auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip to edit.");
        if (clip->takeGroup != model::invalidId)
            return core::Result::failure ("This clip is part of a comp. Flatten its takes (Takes tab) before editing the audio.");

        const auto oldFile = clip->audioFile;
        auto edited = *clip;
        auto result = editAudioClip (edited, song.tempoAt (edited.startBeat), request, audioEditsFolder());
        if (! result.ok())
        {
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
            return result;
        }
        keepTempoMatchAfterEdit (edited);
        // The step joins the clip's processing list (ADR-0087), shown as a chip on the clip.
        const auto clipSeconds = song.secondsAt (clip->startBeat + clip->lengthBeats) - song.secondsAt (clip->startBeat);
        const auto step = processingLabel (request, clip->audioOffsetSeconds, clipSeconds);
        edited.noteProcessing (step);
        checkpoint();
        *song.findClip (clipId) = edited;
        int others = 0;
        if (everyClipOfFile && keepsLength (request.op))
            for (auto& track : song.tracks)
                for (auto& c : track.clips)
                    if (c.id != clipId && c.kind == model::ClipKind::audio && c.takeGroup == model::invalidId && c.audioFile == oldFile)
                    {
                        c.audioFile = edited.audioFile;
                        c.noteProcessing (step);
                        keepTempoMatchAfterEdit (c);
                        ++others;
                    }
        changed();
        setMessage (juce::String (editName (request.op)) + " done"
                    + (others > 0 ? " on this clip and " + juce::String (others) + " more that play the same recording" : juce::String())
                    + ". The original recording is kept, so Undo brings it back.");
        return result;
    }

    core::Result Studio::normalizeClips (const std::vector<model::Id>& clipIds, float peakDb)
    {
        std::vector<model::Clip> done;
        auto result = core::Result::failure ("Select an audio clip to normalize.");
        int left = 0;
        for (const auto id : clipIds)
        {
            const auto* clip = song.findClip (id);
            if (clip == nullptr || clip->kind != model::ClipKind::audio)
                continue;
            if (clip->takeGroup != model::invalidId)
            {
                ++left;
                if (done.empty())
                    result = core::Result::failure ("This clip is part of a comp. Flatten its takes (Takes tab) before editing the audio.");
                continue;
            }
            const auto clipSeconds = song.secondsAt (clip->startBeat + clip->lengthBeats) - song.secondsAt (clip->startBeat);
            AudioEditRequest request;
            request.op = AudioEdit::normalize;
            request.normalizeDb = peakDb;
            request.fromSeconds = clip->audioOffsetSeconds;
            request.toSeconds = clip->audioOffsetSeconds + clipSeconds;
            auto edited = *clip;
            if (const auto r = editAudioClip (edited, song.tempoAt (edited.startBeat), request, audioEditsFolder()); ! r.ok())
            {
                ++left;
                if (done.empty())
                    result = r;
                continue;
            }
            keepTempoMatchAfterEdit (edited);
            edited.noteProcessing (processingLabel (request, clip->audioOffsetSeconds, clipSeconds));
            done.push_back (std::move (edited));
        }
        if (done.empty())
        {
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
            return result;
        }
        checkpoint();
        for (auto& edited : done)
            *song.findClip (edited.id) = edited;
        changed();
        const auto n = static_cast<int> (done.size());
        setMessage ("Normalized " + (n == 1 ? juce::String ("the clip") : juce::String (n) + " clips") + " to " + juce::String (juce::roundToInt (peakDb)) + " dB"
                    + (left > 0 ? ", " + juce::String (left) + " left as " + (left == 1 ? "it was" : "they were") : juce::String())
                    + ". The original recording is kept, so Undo brings it back.");
        return core::Result::success();
    }

    core::Result Studio::applySpectralRepair (model::Id clipId, const dsp::spectralRepair::Request& request,
                                              bool everyClipOfFile, dsp::spectralRepair::Report* reportOut)
    {
        const auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip to repair.");
        if (clip->takeGroup != model::invalidId)
            return core::Result::failure ("Flatten takes (Takes tab) before applying Spectral Repair.");

        const auto oldFile = clip->audioFile;
        auto edited = *clip;
        auto req = request;
        req.expectedSourceFile = oldFile;
        auto result = editAudioClipSpectral (edited, req, audioEditsFolder(), reportOut);
        if (! result.ok())
        {
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
            return result;
        }
        keepTempoMatchAfterEdit (edited);
        const auto step = spectralOperationLabel (req);
        edited.noteProcessing (step);
        checkpoint();
        *song.findClip (clipId) = edited;
        int others = 0;
        if (everyClipOfFile)
            for (auto& track : song.tracks)
                for (auto& c : track.clips)
                    if (c.id != clipId && c.kind == model::ClipKind::audio && c.takeGroup == model::invalidId && c.audioFile == oldFile)
                    {
                        c.audioFile = edited.audioFile;
                        c.noteProcessing (step);
                        keepTempoMatchAfterEdit (c);
                        ++others;
                    }
        clearPitchTuneAudition();
        changed();
        setMessage (juce::String::fromUTF8 (step.c_str()) + " applied"
                    + (others > 0 ? " (" + juce::String (others + 1) + " clips)" : juce::String())
                    + ". Original audio preserved (Ctrl+Z undoes).");
        return result;
    }

    core::Result Studio::applyDeReverb (model::Id clipId, const dsp::deReverb::Request& request,
                                        bool everyClipOfFile, dsp::deReverb::Report* reportOut)
    {
        const auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip for Mr DeReverb.");
        if (clip->takeGroup != model::invalidId)
            return core::Result::failure ("Flatten takes (Takes tab) before applying Mr DeReverb.");

        const auto oldFile = clip->audioFile;
        auto edited = *clip;
        auto result = editAudioClipDeReverb (edited, request, audioEditsFolder(), reportOut);
        if (! result.ok())
        {
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
            return result;
        }
        keepTempoMatchAfterEdit (edited);
        const auto step = deReverbOperationLabel (request);
        edited.noteProcessing (step);
        checkpoint();
        *song.findClip (clipId) = edited;
        int others = 0;
        if (everyClipOfFile)
            for (auto& track : song.tracks)
                for (auto& c : track.clips)
                    if (c.id != clipId && c.kind == model::ClipKind::audio && c.takeGroup == model::invalidId && c.audioFile == oldFile)
                    {
                        c.audioFile = edited.audioFile;
                        c.noteProcessing (step);
                        keepTempoMatchAfterEdit (c);
                        ++others;
                    }
        clearPitchTuneAudition();
        changed();
        setMessage (juce::String::fromUTF8 (step.c_str()) + " applied"
                    + (others > 0 ? " (" + juce::String (others + 1) + " clips)" : juce::String())
                    + ". Original audio preserved (Ctrl+Z undoes).");
        return result;
    }

    core::Result Studio::applyMouthRepair (model::Id clipId, const dsp::mouthRepair::ApplyRequest& request,
                                           bool everyClipOfFile, dsp::mouthRepair::ApplyReport* reportOut)
    {
        const auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip for Mouth Click & Plosive Repair.");
        if (clip->takeGroup != model::invalidId)
            return core::Result::failure ("Flatten takes (Takes tab) before applying Mouth Click & Plosive Repair.");

        const auto oldFile = clip->audioFile;
        auto edited = *clip;
        dsp::mouthRepair::ApplyReport localRep;
        auto result = editAudioClipMouthRepair (edited, request, audioEditsFolder(), &localRep);
        if (reportOut != nullptr)
            *reportOut = localRep;
        if (! result.ok())
        {
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
            return result;
        }
        keepTempoMatchAfterEdit (edited);
        const auto step = mouthRepairOperationLabel (localRep);
        edited.noteProcessing (step);
        checkpoint(); // Single Undo step for the entire reviewed accepted group
        *song.findClip (clipId) = edited;
        int others = 0;
        if (everyClipOfFile)
            for (auto& track : song.tracks)
                for (auto& c : track.clips)
                    if (c.id != clipId && c.kind == model::ClipKind::audio && c.takeGroup == model::invalidId && c.audioFile == oldFile)
                    {
                        c.audioFile = edited.audioFile;
                        c.noteProcessing (step);
                        keepTempoMatchAfterEdit (c);
                        ++others;
                    }
        clearPitchTuneAudition();
        changed();
        setMessage (juce::String::fromUTF8 (step.c_str()) + " applied"
                    + (others > 0 ? " (" + juce::String (others + 1) + " clips)" : juce::String())
                    + ". Original audio preserved (1-step Ctrl+Z undoes entire group).");
        return result;
    }

    juce::File Studio::pitchAnalysisCacheFolder()
    {
        return SessionRecovery::defaultFolder().getSiblingFile ("Cache").getChildFile ("pitch-analysis");
    }

    core::Result Studio::applyPitchTuneEdit (model::Id clipId, model::PitchTuneEdit edit,
                                             const juce::File& renderedWav, std::uint64_t expectedRevision)
    {
        auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("The clip is no longer in this song.");
        if (clip->takeGroup != model::invalidId)
            return core::Result::failure ("Detach or flatten this comp piece before committing PitchTune edits.");
        if (! renderedWav.existsAsFile())
            return core::Result::failure ("Rendered Vocal PitchTune audio file could not be found.");

        const auto currentSource = (clip->pitchEdit && ! clip->pitchEdit->sourceFile.empty())
                                       ? clip->pitchEdit->sourceFile
                                       : clip->audioFile;
        if (edit.sourceFile != currentSource)
            return core::Result::failure ("The clip's source audio changed; stale PitchTune render ignored.");
        if (clip->pitchEdit && expectedRevision > 0 && expectedRevision < clip->pitchEdit->editRevision)
            return core::Result::failure ("A newer PitchTune edit is already applied; stale render ignored.");

        edit.editRevision = std::max (edit.editRevision, expectedRevision);
        edit.renderedFile = renderedWav.getFullPathName().toStdString();

        checkpoint();
        clip = song.findClip (clipId);
        if (clip == nullptr)
            return core::Result::failure ("The clip was removed before the edit could be applied.");
        clip->audioFile = edit.renderedFile;
        clip->pitchEdit = std::move (edit);
        if (std::find (clip->processing.begin(), clip->processing.end(), "Vocal PitchTune") == clip->processing.end())
            clip->noteProcessing ("Vocal PitchTune");
        changed();
        setMessage ("Vocal PitchTune applied to clip (original recording preserved).");
        return core::Result::success();
    }

    core::Result Studio::revertClipPitchTune (model::Id clipId)
    {
        auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        if (! clip->pitchEdit || clip->pitchEdit->sourceFile.empty())
            return core::Result::failure ("This clip has no Vocal PitchTune edits to revert.");

        const auto originalPath = clip->pitchEdit->sourceFile;
        checkpoint();
        clip = song.findClip (clipId);
        if (clip == nullptr)
            return core::Result::failure ("The clip was removed.");
        clip->audioFile = originalPath;
        clip->pitchEdit.reset();
        clip->processing.erase (std::remove (clip->processing.begin(), clip->processing.end(), "Vocal PitchTune"),
                                clip->processing.end());
        changed();
        setMessage ("Reverted clip to original vocal recording.");
        return core::Result::success();
    }

    model::Id Studio::detachCompClipForPitchTune (model::Id clipId)
    {
        const model::Track* ownerTrack = nullptr;
        const model::Clip* sourceClip = nullptr;
        for (const auto& t : song.tracks)
            for (const auto& c : t.clips)
                if (c.id == clipId)
                {
                    ownerTrack = &t;
                    sourceClip = &c;
                    break;
                }
        if (ownerTrack == nullptr || sourceClip == nullptr || sourceClip->kind != model::ClipKind::audio)
            return model::invalidId;
        if (sourceClip->takeGroup == model::invalidId)
            return clipId;

        const auto trackId = ownerTrack->id;
        auto detached = *sourceClip;
        detached.takeGroup = model::invalidId;
        detached.sourceTake = model::invalidId;

        checkpoint();
        auto* track = song.findTrack (trackId);
        if (track == nullptr)
            return model::invalidId;
        // Mute the underlying comp segment by muting only the detached piece's original clip?
        // Better: create a standalone clip copy on a new lane/track or replace comp piece cleanly
        // by flattening only this copy onto a new track right below so the take group stays 100% reversible!
        const auto newTrackId = song.addTrack (track->name + " (PitchTune)", model::TrackKind::audio);
        auto* newTrack = song.findTrack (newTrackId);
        newTrack->mixerChannel = track->mixerChannel;
        newTrack->colour = track->colour;
        newTrack->folder = track->folder;
        detached.id = song.newId();
        newTrack->clips.push_back (detached);
        if (auto* orig = song.findClip (clipId))
            orig->muted = true;
        changed();
        selectClip (detached.id);
        setMessage ("Created independent vocal copy for PitchTune (original comp preserved; Undo reverses).");
        return detached.id;
    }

    void Studio::setPitchTuneAudition (engine::ProjectPlayer::PitchTuneAudition audition)
    {
        if (audio.projectPlayer().pitchTuneAudition() == audition)
            return;
        audio.projectPlayer().setPitchTuneAudition (std::move (audition));
        pushToEngine();
    }

    void Studio::clearPitchTuneAudition()
    {
        if (! audio.projectPlayer().pitchTuneAudition().active())
            return;
        audio.projectPlayer().clearPitchTuneAudition();
        pushToEngine();
    }

    engine::ProjectPlayer::PitchTuneAudition Studio::pitchTuneAudition() const
    {
        return audio.projectPlayer().pitchTuneAudition();
    }

    void Studio::setVocalRiderPreview (engine::ProjectPlayer::VocalRiderPreview preview)
    {
        if (audio.projectPlayer().vocalRiderPreview() == preview)
            return;
        audio.projectPlayer().setVocalRiderPreview (std::move (preview));
        pushToEngine();
    }

    void Studio::clearVocalRiderPreview()
    {
        if (! audio.projectPlayer().vocalRiderPreview().active())
            return;
        audio.projectPlayer().clearVocalRiderPreview();
        pushToEngine();
    }

    engine::ProjectPlayer::VocalRiderPreview Studio::vocalRiderPreview() const
    {
        return audio.projectPlayer().vocalRiderPreview();
    }

    model::Id Studio::exportPitchTuneToMidiPattern (model::Id clipId, const std::vector<model::PitchTuneNote>& notes,
                                                    bool includePitchBend)
    {
        auto before = song;
        const auto built = buildVocalMidiPattern (song, clipId, notes, includePitchBend);
        if (built.patternId == model::invalidId)
        {
            song = std::move (before);
            setMessage ("No analyzed vocal notes to convert to MIDI.");
            return model::invalidId;
        }
        checkpointFrom (std::move (before));
        changed();
        selectPattern (built.patternId);
        selectInstrument (built.instrumentId);
        selectTrack (built.trackId);
        setMessage ("Audio to MIDI: created " + juce::String (built.noteCount)
                    + (built.noteCount == 1 ? " note" : " notes")
                    + (includePitchBend ? " with pitch bend (+/-2 st)." : "."));
        return built.patternId;
    }

    core::Result Studio::exportPitchTuneToMidiFile (model::Id clipId, const std::vector<model::PitchTuneNote>& notes,
                                                    const juce::File& targetMidi, bool includePitchBend)
    {
        auto copy = song;
        copy.clearListeners();
        const auto built = buildVocalMidiPattern (copy, clipId, notes, includePitchBend);
        if (built.patternId == model::invalidId)
            return core::Result::failure ("No analyzed vocal notes to export to MIDI.");
        const auto res = exportPianoRollMidi (copy, built.patternId, built.instrumentId, targetMidi);
        if (res.ok())
            setMessage ("Exported " + juce::String (built.noteCount) + " vocal notes to " + targetMidi.getFileName());
        return res;
    }

    core::Result Studio::bakeClip (model::Id clipId, BakeWhat what)
    {
        const auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        auto edited = *clip;
        auto result = app::bakeClip (edited, song.tempoAt (edited.startBeat), what, audioEditsFolder());
        if (! result.ok())
        {
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
            return result;
        }
        keepTempoMatchAfterEdit (edited);
        if (what == BakeWhat::gain)
        {
            const auto db = juce::Decibels::gainToDecibels (clip->gain, -100.0f);
            edited.noteProcessing ("Gain " + juce::String (db > 0.0f ? "+" : "").toStdString() + juce::String (db, 1).toStdString() + " dB (baked)");
        }
        else
            edited.noteProcessing ("Fades (baked)");
        checkpoint();
        *song.findClip (clipId) = edited;
        changed();
        setMessage (what == BakeWhat::gain ? "Clip gain baked into a new file; the clip is back at 0 dB."
                                           : "Fades baked into a new file; the clip's fade handles are reset.");
        return result;
    }

    core::Result Studio::normalizeClipGain (model::Id clipId, float peakDb)
    {
        const auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        float peak = 0.0f;
        auto result = clipPeak (*clip, song.tempoAt (clip->startBeat), peak);
        if (result.ok() && peak <= 1.0e-6f)
            result = core::Result::failure ("The clip is silent, so there is nothing to normalize.");
        if (! result.ok())
        {
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
            return result;
        }
        checkpoint();
        song.findClip (clipId)->gain = juce::jlimit (0.0f, 4.0f, juce::Decibels::decibelsToGain (peakDb) / peak);
        changed();
        setMessage ("Clip gain set to " + juce::String (juce::Decibels::gainToDecibels (song.findClip (clipId)->gain), 1)
                    + " dB, so its loudest peak is " + juce::String (peakDb, 1) + " dB. The file is unchanged.");
        return result;
    }

    void Studio::automationGesture (model::AutomationTarget target, int channel, model::Id effectId, const std::string& param, bool begin, int sendTarget)
    {
        const auto* lane = song.findLaneFor (target, channel, effectId, param, sendTarget);
        if (lane == nullptr)
            return;
        if (begin)
            touchedLanes.insert (lane->id);
        else
            touchedLanes.erase (lane->id);
        pollAutomation();   // start or end a Touch pass right away, not on the next tick
    }

    void Studio::setLaneMode (model::Id laneId, model::AutomationMode mode)
    {
        auto* lane = song.findLane (laneId);
        if (lane == nullptr || lane->mode == mode)
            return;
        // A pass in progress is written before the mode changes.
        if (auto it = automationWriters.find (laneId); it != automationWriters.end())
            if (it->second.tick (model::AutomationMode::read, false, playhead(), 0.0f, false))
            {
                checkpoint();
                it->second.commitTo (*song.findLane (laneId), 0.0f);
                changed();
            }
        checkpoint();
        song.findLane (laneId)->mode = mode;
        changed();
        setMessage (juce::String ("Lane mode: ") + model::automationModeName (mode)
                    + (mode == model::AutomationMode::read ? ""
                       : mode == model::AutomationMode::off ? ". The lane is ignored; the control stays where you set it."
                       : mode == model::AutomationMode::trim ? ". Play and move the control to raise or lower the whole curve; its points stay."
                       : mode == model::AutomationMode::write ? ". It writes the control's value for one pass, then switches to Touch."
                                                               : ". Play and move the control to write."));
    }

    std::optional<float> Studio::automatedValue (model::AutomationTarget target, int channel, model::Id effectId, const std::string& param, int sendTarget) const
    {
        // The control's lane, with automation clips written in (ADR-0085).
        model::AutomationLane control;
        bool hasLane = false;
        for (const auto& lane : song.automation)
            if (lane.target == target && lane.channel == channel
                && (target != model::AutomationTarget::effectParam || (lane.effectId == effectId && (param.empty() || lane.param == param)))
                && (target != model::AutomationTarget::sendLevel || lane.sendTarget == sendTarget))
            {
                control = lane;
                hasLane = true;
                break;
            }
        if (! hasLane)
        {
            if (song.automationClips.empty())
                return std::nullopt;
            control.target = target;
            control.channel = channel;
            control.effectId = effectId;
            control.param = param;
            control.sendTarget = sendTarget;
            if (target == model::AutomationTarget::effectParam && param.empty())
                return std::nullopt;
            if (target == model::AutomationTarget::sendLevel && sendTarget <= 0)
                return std::nullopt;
        }
        if (hasLane && control.mode == model::AutomationMode::trim && touchedLanes.count (control.id) > 0)
            return std::nullopt;   // the control is being moved to set the trim (ADR-0091)
        const auto played = model::autoclips::effectiveLane (song, control, hasLane);
        if (! played || played->points.empty() || audio.projectPlayer().isAutomationOverridden (played->id))
            return std::nullopt;
        const auto value = played->valueAt (audio.projectPlayer().playheadBeat());
        const auto range = engine::builtInRange (song, control);
        return hasLane && control.mode != model::AutomationMode::off ? model::trimmed (control, value, range ? &*range : nullptr) : value;
    }

    void Studio::pollAutomation()
    {
        auto& player = audio.projectPlayer();
        const auto playing = player.isPlaying();
        const auto beat = player.playheadBeat();

        // Lanes that went away stop writing.
        for (auto it = automationWriters.begin(); it != automationWriters.end();)
        {
            if (song.findLane (it->first) == nullptr)
            {
                player.setAutomationOverride (it->first, false);
                touchedLanes.erase (it->first);
                it = automationWriters.erase (it);
            }
            else
                ++it;
        }

        bool committed = false, trimmedNow = false;
        for (auto& lane : song.automation)
        {
            // Trim (ADR-0091): moving the control offsets the whole curve; no points are written.
            const auto range = engine::builtInRange (song, lane);
            const auto* r = range ? &*range : nullptr;
            if (lane.mode == model::AutomationMode::trim && lane.enabled && ! lane.points.empty() && model::canTrim (lane, r)
                && touchedLanes.count (lane.id) > 0)
            {
                const auto trim = model::trimFor (lane, lane.valueAt (beat), automation::currentControlValue (song, lane), r);
                if (std::abs (trim - lane.trim) > 1.0e-3f)
                {
                    lane.trim = trim;
                    trimmedNow = true;
                }
            }
            if ((lane.mode == model::AutomationMode::read || lane.mode == model::AutomationMode::off || lane.mode == model::AutomationMode::trim)
                && automationWriters.count (lane.id) == 0)
                continue;
            auto& writer = automationWriters[lane.id];
            const auto mode = lane.enabled ? lane.mode : model::AutomationMode::read;
            const auto touched = touchedLanes.count (lane.id) > 0;
            if (writer.tick (mode, playing, beat, automation::currentControlValue (song, lane), touched))
            {
                if (! committed)
                    checkpoint();   // all lanes finishing on this tick share one undo step
                committed = true;
                // Thin to a small part of the control's range (on its own scale).
                const auto span = std::abs (automation::fromNorm (song, lane, 1.0f) - automation::fromNorm (song, lane, 0.0f));
                writer.commitTo (lane, span * 0.002f);
                if (lane.mode == model::AutomationMode::write)
                    lane.mode = model::AutomationMode::touch;   // one Write pass, then Touch, so the next play does not overwrite it
            }
            player.setAutomationOverride (lane.id, writer.isWriting());
        }
        if (committed)
        {
            changed();
            setMessage ("Automation written.");
        }
        else if (trimmedNow)
            changed();   // the trim moved (undo step taken when the control was grabbed)
    }

    void Studio::setClipLoop (model::Id clipId, bool on)
    {
        auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio || clip->loop == on)
            return;
        checkpoint();
        clip->loop = on;
        changed();
    }

    core::Result Studio::setClipSourceTempo (model::Id clipId, double sourceBpm)
    {
        auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("Select an audio clip.");
        if (sourceBpm > 0.0 && (sourceBpm < 20.0 || sourceBpm > 999.0))
            return core::Result::failure ("Enter a tempo between 20 and 999 BPM.");
        checkpoint();
        if (sourceBpm > 0.0)
            model::enableTempoMatch (*clip, sourceBpm);
        else
            model::disableTempoMatch (*clip);
        const auto id = clip->id;
        changed();   // stretches it (refitTempoClips)
        if (const auto* c = song.findClip (id); c != nullptr && sourceBpm > 0.0)
        {
            const double targetBpm = c->fittedBpm > 0.0 ? c->fittedBpm : song.tempoAt (c->startBeat);
            setMessage ("Matched from " + juce::String (sourceBpm, 2) + " BPM to the song tempo (" + juce::String (targetBpm, 2)
                        + " BPM); it follows tempo changes.");
        }
        else
            setMessage ("Tempo match off: the clip plays its recording at its own speed.");
        return core::Result::success();
    }

    core::Result Studio::applyImportTempo (model::Id clipId, double clipBpm, ImportTempo choice)
    {
        const auto* clip = song.findClip (clipId);
        if (clip == nullptr || clip->kind != model::ClipKind::audio)
            return core::Result::failure ("The imported clip is gone.");
        if (choice == ImportTempo::leave)
        {
            setMessage ("The clip plays at its own speed (" + juce::String (clipBpm, 1) + " BPM); the song stays at "
                        + juce::String (song.bpm, 1) + " BPM.");
            return core::Result::success();
        }
        if (clipBpm < 20.0 || clipBpm > 999.0)
            return core::Result::failure ("Enter a tempo between 20 and 999 BPM.");
        if (choice == ImportTempo::fit)
            return setClipSourceTempo (clipId, clipBpm);
        checkpoint();
        song.setTempo (clipBpm);   // audio clips keep their length in seconds
        changed();
        setMessage ("The song tempo is now " + juce::String (song.bpm, 1) + " BPM, the clip's tempo.");
        return core::Result::success();
    }

    core::Result Studio::copyAudio (model::Id clipId, double fromSeconds, double toSeconds)
    {
        const auto* clip = song.findClip (clipId);
        if (clip == nullptr)
            return core::Result::failure ("Select an audio clip.");
        AudioClipboard board;
        auto result = copyAudioRange (*clip, song.tempoAt (clip->startBeat), fromSeconds, toSeconds, board);
        if (result.ok())
        {
            audioBoard = std::move (board);
            setMessage ("Copied " + juce::String (audioClipboardSeconds(), 2) + " s of audio.");
        }
        else
        {
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
        }
        return result;
    }

    core::Result Studio::cutAudio (model::Id clipId, double fromSeconds, double toSeconds)
    {
        if (auto copied = copyAudio (clipId, fromSeconds, toSeconds); ! copied.ok())
            return copied;
        AudioEditRequest r;
        r.op = AudioEdit::remove;
        r.fromSeconds = fromSeconds;
        r.toSeconds = toSeconds;
        return editAudio (clipId, r);
    }

    core::Result Studio::pasteAudio (model::Id clipId, double atSeconds)
    {
        AudioEditRequest r;
        r.op = AudioEdit::paste;
        r.fromSeconds = r.toSeconds = atSeconds;
        r.insertion = &audioBoard;
        return editAudio (clipId, r);
    }

    void Studio::selectClip (model::Id id)
    {
        if (id == clipSel)
            return;
        clipSel = id;
        if (auto* clip = song.findClip (id); clip != nullptr && clip->kind == model::ClipKind::pattern)
            patternSel = clip->patternId;
        listeners.call ([] (Listener& l) { l.selectionChanged(); });
    }

    // Transport ----------------------------------------------------------------------
    void Studio::setLoudnessTarget (float lufs)
    {
        lufs = std::clamp (lufs, -30.0f, -5.0f);
        if (lufs == loudnessTargetLufs)
            return;
        loudnessTargetLufs = lufs;
        if (onAppSettingChanged)
            onAppSettingChanged();
    }

    void Studio::togglePlay()
    {
        auto& p = audio.projectPlayer();
        if (p.isPlaying())
        {
            if (isRecording())
                finishRecording();
            p.stop();
        }
        else
        {
            // After stopping by itself at the end, Play starts the song again from the top.
            if (stoppedAtEnd && std::abs (p.playheadBeat() - song.contentEndBeat()) < 1.0e-3)
                p.setPlayheadBeat (song.loopEnabled && song.loopEndBeat > song.loopStartBeat ? song.loopStartBeat : 0.0);
            p.play();
        }
        stoppedAtEnd = false;
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::stopAtSongEnd()
    {
        auto& player = audio.projectPlayer();
        if (! player.isPlaying() || patternPlay)   // Pattern mode loops the pattern for ever
        {
            endWatchBeat = -1.0;
            return;
        }
        const auto beat = player.playheadBeat();
        const auto previous = endWatchBeat;
        endWatchBeat = beat;
        if (previous < 0.0 || isRecording())
            return;
        const bool anyClip = std::any_of (song.tracks.begin(), song.tracks.end(), [] (const model::Track& t) { return ! t.clips.empty(); });
        if (! anyClip)
            return;   // an empty song keeps running, for playing along or the looper
        const auto end = song.contentEndBeat();
        if (! (previous < end && beat >= end))
            return;   // only when the playhead crosses the end, so starting past it plays on
        // A loop that reaches past the last clip brings the playhead back by itself.
        if (song.loopEnabled && song.loopEndBeat > song.loopStartBeat && beat < song.loopEndBeat && previous >= song.loopStartBeat - 1.0e-6)
            return;
        // Looper pads that play or record keep the transport running.
        if (player.looperRecordPhase() != engine::ProjectPlayer::LoopRecordPhase::none)
            return;
        for (int pad = 0; pad < model::Looper::numPads; ++pad)
            if (player.looperPadState (pad) != engine::ProjectPlayer::PadState::stopped)
                return;

        player.stop();
        player.setPlayheadBeat (end);
        endWatchBeat = -1.0;
        stoppedAtEnd = true;
        setMessage ("Stopped at the end of the song. Play starts it again from the top.");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::stop()
    {
        auto& p = audio.projectPlayer();
        if (isRecording())
            finishRecording();

        if (p.isPlaying())
            p.stop();
        else
        {
            p.setPlayheadBeat (song.loopEnabled && ! patternPlay ? song.loopStartBeat : 0.0);
            p.panic();   // a second Stop also silences anything stuck (a plugin that missed a note off)
        }
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::setPlayhead (double beat)
    {
        audio.projectPlayer().setPlayheadBeat (std::max (0.0, beat));
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::toggleLoop()
    {
        checkpoint();
        song.loopEnabled = ! song.loopEnabled;
        if (song.loopEnabled && punch)
        {
            punch = false;   // Loop and Punch exclude each other (ADR-0034)
            setMessage ("Loop on, punch off");
        }
        changed();
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::toggleMetronome()
    {
        auto& p = audio.projectPlayer();
        p.setMetronome (! p.metronome());
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::panic()
    {
        audio.projectPlayer().panic();
    }

    // Markers ---------------------------------------------------------------------------------
    model::Id Studio::addMarker (double beat, std::string name)
    {
        if (song.markers.size() >= model::Project::maxMarkers)
            return model::invalidId;
        if (name.empty())
            name = "Marker " + std::to_string (song.markers.size() + 1);
        checkpoint();
        const auto id = song.addMarker (beat, std::move (name));
        changed();
        return id;
    }

    void Studio::renameMarker (model::Id id, const std::string& name)
    {
        auto* m = song.findMarker (id);
        if (m == nullptr || m->name == name)
            return;
        checkpoint();
        song.findMarker (id)->name = name;
        changed();
    }

    void Studio::moveMarker (model::Id id, double beat)
    {
        if (const auto* m = song.findMarker (id); m == nullptr || std::abs (m->beat - std::max (0.0, beat)) < 1.0e-9)
            return;
        checkpoint();
        song.moveMarker (id, beat);
        changed();
    }

    void Studio::removeMarker (model::Id id)
    {
        if (song.findMarker (id) == nullptr)
            return;
        checkpoint();
        song.removeMarker (id);
        changed();
    }

    bool Studio::goToMarker (int index)
    {
        if (index < 0 || index >= static_cast<int> (song.markers.size()))
            return false;
        setPlayhead (song.markers[static_cast<size_t> (index)].beat);
        return true;
    }

    bool Studio::goToNextMarker()
    {
        if (const auto* m = song.nextMarker (playhead()))
        {
            setPlayhead (m->beat);
            return true;
        }
        return false;
    }

    bool Studio::goToPreviousMarker()
    {
        // While playing, the playhead has already moved on: a small grace jumps past the marker just left.
        const auto grace = isPlaying() ? 0.5 : 0.0;
        if (const auto* m = song.previousMarker (playhead() - grace))
        {
            setPlayhead (m->beat);
            return true;
        }
        setPlayhead (0.0);
        return true;
    }

    bool Studio::moveSongSection (double fromBeat, double toBeat, double destBeat)
    {
        auto before = song;
        if (! model::arrangements::moveSection (song, fromBeat, toBeat, destBeat))
            return false;
        checkpointFrom (std::move (before));
        changed();
        return true;
    }

    bool Studio::duplicateSongSection (double fromBeat, double toBeat, double insertAtBeat)
    {
        auto before = song;
        if (! model::arrangements::duplicateSection (song, fromBeat, toBeat, insertAtBeat))
            return false;
        checkpointFrom (std::move (before));
        changed();
        return true;
    }

    juce::File Studio::recordingsFolder() const
    {
        if (currentFile.existsAsFile())
            return currentFile.getParentDirectory().getChildFile (currentFile.getFileNameWithoutExtension() + " Audio");
        return userLibraryFolder().getChildFile ("Recordings");
    }

    juce::Array<juce::File> Studio::pluginFolders() const
    {
        auto dirs = engine::standardPluginFolders();
        for (const auto& extra : userFolders.plugins)
            dirs.addIfNotAlreadyThere (juce::File (extra));
        return dirs;
    }

    // Browser (ADR-0066) ------------------------------------------------------------------
    juce::File Studio::browserLibraryFile()
    {
        return setup::appSettingsOptions().getDefaultFile().getSiblingFile ("browser.json");
    }

    void Studio::saveBrowserLibrary()
    {
        if (library.isDirty() && ! library.save (browserLibraryFile()))
            setMessage ("Could not save the browser's starred items and tags to " + browserLibraryFile().getFullPathName());
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    // Sample library (ADR-0095) ------------------------------------------------------------
    juce::File Studio::sampleLibraryFile()
    {
        return setup::appSettingsOptions().getDefaultFile().getSiblingFile ("sample-library.json");
    }

    juce::Array<juce::File> Studio::sampleFolders() const
    {
        juce::Array<juce::File> roots { userLibraryFolder() };
        for (const auto& extra : userFolders.samples)
            roots.addIfNotAlreadyThere (juce::File (extra));
        return roots;
    }

    void Studio::scanSamples()
    {
        if (sampleScanner != nullptr || samplesInMemory)
            return;
        sampleScanner = std::make_unique<sampleLibrary::Scanner> (sampleFolders(), samples);
        sampleScanner->begin();
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    void Studio::stopSampleScan()
    {
        if (sampleScanner == nullptr)
            return;
        sampleScanner->cancel();
        sampleScanner.reset();   // waits for the thread; files it reached are dropped
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    juce::String Studio::sampleScanStatus() const
    {
        return sampleScanner != nullptr ? sampleScanner->status() : juce::String();
    }

    void Studio::pollSampleScan()
    {
        if (sampleScanner == nullptr || ! sampleScanner->finished())
            return;
        auto scanned = sampleScanner->take();
        sampleScanner.reset();
        // Corrections made while the scan ran win over what it found.
        for (const auto& [path, e] : samples.entries())
            if (e.source == model::samples::Source::user)
                if (const auto* now = scanned.find (juce::String::fromUTF8 (path.c_str())); now != nullptr && now->source != model::samples::Source::user)
                    (void) scanned.correct (juce::String::fromUTF8 (path.c_str()), e.category);
        samples = std::move (scanned);
        if (! samplesInMemory && ! samples.save (sampleLibraryFile()))
            setMessage ("Could not save the sample library to " + sampleLibraryFile().getFullPathName());
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    void Studio::correctSample (const juce::String& path, model::samples::Category c)
    {
        if (! samples.correct (path, c))
        {
            model::samples::Entry e;
            e.path = path.toStdString();
            model::samples::correct (e, c);
            samples.put (e);
        }
        if (! samplesInMemory && ! samples.save (sampleLibraryFile()))
            setMessage ("Could not save the sample library to " + sampleLibraryFile().getFullPathName());
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    void Studio::setSampleLibraryInMemory (sampleLibrary::Library lib)
    {
        stopSampleScan();
        similarityJob.reset();
        samplesInMemory = true;
        samples = std::move (lib);
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    // Find similar sounds (ADR-0158) -------------------------------------------------------
    void Studio::findSimilarSamples (const juce::File& target)
    {
        if (similarityJob != nullptr)
        {
            similarityJob->cancel();
            similarityJob.reset();
        }
        similarTarget = target;
        similarActive = true;
        similarResults.clear();
        similarErrorText.clear();

        if (! target.existsAsFile())
        {
            similarErrorText = "Source file is missing: " + target.getFileName();
            setMessage (similarErrorText);
            listeners.call ([] (Listener& l) { l.libraryChanged(); });
            return;
        }

        auto roots = sampleFolders();
        roots.addIfNotAlreadyThere (recordingsFolder());
        const auto parent = target.getParentDirectory();
        if (parent.isDirectory())
        {
            bool covered = false;
            for (const auto& r : roots)
                if (target.isAChildOf (r) || parent == r)
                {
                    covered = true;
                    break;
                }
            if (! covered)
                roots.addIfNotAlreadyThere (parent);
        }

        similarityJob = std::make_unique<sampleLibrary::SimilarityJob> (target, roots, samples);
        similarityJob->begin();
        setMessage ("Finding similar sounds for " + target.getFileName() + "...");
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    void Studio::cancelSimilarSearch()
    {
        if (similarityJob == nullptr)
            return;
        similarityJob->cancel();
        similarityJob.reset();
        similarActive = false;
        similarResults.clear();
        similarErrorText.clear();
        similarTarget = juce::File();
        setMessage ("Cancelled similar sound search.");
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    void Studio::clearSimilarSearch()
    {
        if (similarityJob != nullptr)
        {
            similarityJob->cancel();
            similarityJob.reset();
        }
        similarActive = false;
        similarResults.clear();
        similarErrorText.clear();
        similarTarget = juce::File();
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    juce::String Studio::similarSearchStatus() const
    {
        return similarityJob != nullptr ? similarityJob->status() : juce::String();
    }

    void Studio::pollSimilarSearch()
    {
        if (similarityJob == nullptr || ! similarityJob->finished())
            return;
        auto res = similarityJob->take();
        similarityJob.reset();
        if (res.cancelled)
            return;

        // Keep any category corrections the user made while the search was running.
        for (const auto& [path, e] : samples.entries())
            if (e.source == model::samples::Source::user)
                if (const auto* now = res.updatedLibrary.find (juce::String::fromUTF8 (path.c_str()));
                    now != nullptr && now->source != model::samples::Source::user)
                    (void) res.updatedLibrary.correct (juce::String::fromUTF8 (path.c_str()), e.category);

        samples = std::move (res.updatedLibrary);
        if (! samplesInMemory && ! samples.save (sampleLibraryFile()))
            setMessage ("Could not save the sample library to " + sampleLibraryFile().getFullPathName());

        similarResults = std::move (res.matches);
        similarErrorText = res.error;
        if (similarErrorText.isNotEmpty())
            setMessage (similarErrorText);
        else
            setMessage ("Found " + juce::String (static_cast<int> (similarResults.size()))
                        + (similarResults.size() == 1 ? " similar sound for " : " similar sounds for ")
                        + similarTarget.getFileName() + ".");
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    void Studio::setSimilarResultsInMemory (const juce::File& target, std::vector<model::samples::SimilarMatch> matches)
    {
        if (similarityJob != nullptr)
        {
            similarityJob->cancel();
            similarityJob.reset();
        }
        similarTarget = target;
        similarResults = std::move (matches);
        similarErrorText.clear();
        similarActive = true;
        listeners.call ([] (Listener& l) { l.libraryChanged(); });
    }

    juce::String Studio::previewAudioFile (const juce::File& file, bool wholeFile)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (previewFormats.createReaderFor (file));
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
        {
            stopPreview();
            return "Cannot play " + file.getFileName();
        }
        const auto limitSeconds = wholeFile ? 600.0 : previewSeconds;
        const auto frames = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples,
                                                                     static_cast<juce::int64> (limitSeconds * reader->sampleRate)));
        auto asset = std::make_shared<engine::AudioAsset>();
        asset->sampleRate = reader->sampleRate;
        asset->buffer.setSize (static_cast<int> (std::min (2u, std::max (1u, reader->numChannels))), frames);
        if (! reader->read (&asset->buffer, 0, frames, 0, true, asset->buffer.getNumChannels() > 1))
        {
            stopPreview();
            return "Cannot read " + file.getFileName();
        }
        audio.projectPlayer().previewAudio (std::move (asset), 0.0);
        return {};
    }

    void Studio::previewBuffer (const juce::AudioBuffer<float>& source, double sampleRate, double startSeconds, float gainDb)
    {
        // Coordinate both Ref controls so legacy preview and Mr Translate Reference are never audible together.
        if (translateState().source == dsp::TranslateSource::reference)
        {
            auto st = translateState();
            st.source = dsp::TranslateSource::mix;
            audio.engineProcessor().setTranslateState (st);
        }
        const auto start = juce::jlimit (0, source.getNumSamples(), static_cast<int> (std::max (0.0, startSeconds) * sampleRate));
        const auto frames = source.getNumSamples() - start;
        if (sampleRate <= 0.0 || frames <= 0 || source.getNumChannels() == 0)
        {
            stopPreview();
            return;
        }
        auto asset = std::make_shared<engine::AudioAsset>();
        asset->sampleRate = sampleRate;
        asset->buffer.setSize (std::min (2, source.getNumChannels()), frames);
        for (int ch = 0; ch < asset->buffer.getNumChannels(); ++ch)
            asset->buffer.copyFrom (ch, 0, source, ch, start, frames);
        asset->buffer.applyGain (juce::Decibels::decibelsToGain (gainDb));   // the player's own gain stops at unity
        audio.projectPlayer().previewAudio (std::move (asset), 600.0, 1.0f);
    }

    void Studio::stopPreview()
    {
        audio.projectPlayer().stopPreviewAudio();
    }

    model::Id Studio::sendSampleToSelected (const juce::File& file, bool newStep)
    {
        if (! file.existsAsFile())
        {
            setMessage ("Cannot find " + file.getFullPathName());
            return model::invalidId;
        }
        const auto path = file.getFullPathName().toStdString();
        const auto target = instrumentSel;
        if (const auto* inst = song.findInstrument (target); inst != nullptr && inst->kind == model::InstrumentKind::sampler)
        {
            const auto before = song;
            if (model::rack::setSample (song, target, path) && newStep)
                checkpointFrom (before);
            setMessage ("Sample: " + file.getFileName());
            return target;
        }
        // No sampler selected: a new sampler channel, as dropping the file on the rack does.
        const auto before = song;
        const auto id = song.addInstrument (file.getFileNameWithoutExtension().toStdString(), model::InstrumentKind::sampler);
        model::rack::setSample (song, id, path);
        checkpointFrom (before);
        selectInstrument (id);
        setMessage ("New sampler channel: " + file.getFileName());
        return id;
    }

    juce::File Studio::userLibraryFolder() const
    {
        return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Music Studio");
    }

    void Studio::toggleRecord()
    {
        if (isRecording())
        {
            finishRecording();
            listeners.call ([] (Listener& l) { l.transportChanged(); });
            return;
        }
        // Disengage monitor-only Mr Translate before starting audio or pattern recording (ISO08).
        disengageTranslate();
        if (patternPlay)
        {
            startPatternRecording();   // FL: in Pattern mode, notes go into the selected pattern (ADR-0072)
            return;
        }

        // Record onto a record track first, then the armed track, or arm the selected one (ADR-0089).
        model::Track* target = song.findTrack (model::routing::recordTarget (song, trackSel));
        if (target == nullptr)
        {
            setMessage ("Add a track to record onto.");
            return;
        }

        // Audio from the input and, at the same time, MIDI played on the selected instrument.
        // Whatever actually arrives is kept: notes become a pattern, sound becomes an audio clip.
        recordingInstrument = filter.notes && song.findInstrument (instrumentSel) != nullptr ? instrumentSel : model::invalidId;

        // Notes go to the instrument's own track, sound to the record track (ADR-0219). With an
        // instrument track selected and no track armed for audio, only the notes are recorded.
        recordingNoteTrack = target->id;
        bool wantAudio = filter.audio;
        if (recordingInstrument != model::invalidId && ! punchState.active)
        {
            recordingNoteTrack = model::routing::noteTarget (song, trackSel, recordingInstrument, target->id);
            const bool forAudio = target->kind != model::TrackKind::midi && (target->armed || recordingNoteTrack != trackSel);
            if (! forAudio && song.findTrack (recordingNoteTrack)->kind == model::TrackKind::midi)
            {
                wantAudio = false;
                target = song.findTrack (recordingNoteTrack);
            }
        }

        const auto folder = recordingsFolder();
        recordingFile = folder.getNonexistentChildFile (juce::String (target->name) + " "
                                                        + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"), ".wav");
        const auto started = wantAudio
            ? audio.startRecording (core::pathFromUtf8 (recordingFile.getFullPathName().toStdString()),
                                    target->input.first, target->input.channels)
            : core::Result::failure ("audio is off in the record filter");
        recordingAudio = started.ok();
        if (! recordingAudio && recordingInstrument == model::invalidId)
        {
            setMessage ("Cannot record: " + juce::String::fromUTF8 (started.message().c_str())
                        + (filter.notes ? juce::String (". Select an instrument to record MIDI instead.")
                                        : juce::String (", and notes are off in the record filter.")));
            return;
        }

        if (! target->armed && (wantAudio || target->kind != model::TrackKind::midi))
        {
            checkpoint();
            target->armed = true;
            changed();
        }

        // Punch: record inside the loop range, starting the pre-roll before the punch-in so
        // there is something to play along to (ADR-0034).
        recordPunch = punch && song.loopEndBeat > song.loopStartBeat;
        if (recordPunch && ! isPlaying())
            audio.projectPlayer().setPlayheadBeat (std::max (0.0, song.loopStartBeat - preRoll * song.beatsPerBar()));

        recordingTrack = target->id;
        recordingOver = recordOverSetting;
        audio.projectPlayer().resetLoopCount();
        recordStartFallback = playhead();
        recordMidiFrom = playhead();
        recordedMidi.clear();
        { std::vector<model::NoteDetail> stale; audio.drainNoteDetails (stale); }   // MIDI 2.0 detail from before this take
        live = {};
        live.trackId = target->id;
        live.noteTrackId = recordingNoteTrack;
        live.fromBeat = playhead();
        audio.inputPeak();   // forget the level from before recording
        audio.projectPlayer().setMidiCapture (recordingInstrument != model::invalidId);
        const auto countBeats = model::countInBeats (countInSetting, song.beatsPerBar());
        const bool counting = ! isPlaying() && countBeats > 0.0;
        if (counting)
            audio.projectPlayer().playWithCountIn (countBeats);
        else if (! isPlaying())
            audio.projectPlayer().play();

        juce::String what = recordingAudio ? "audio" : "";
        if (recordingInstrument != model::invalidId)
            what << (recordingAudio ? " and " : "") << "MIDI for " << juce::String::fromUTF8 (song.findInstrument (recordingInstrument)->name.c_str());
        if (recordPunch)
            what << ", punch bars " << juce::String (song.loopStartBeat / song.beatsPerBar() + 1.0, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".")
                     << " to " << juce::String (song.loopEndBeat / song.beatsPerBar(), 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
        if (counting)
            what << " after a " << model::countInName (countInSetting) << " count-in";
        if (! punchState.active && recordingOver != model::RecordOver::layer)
            what << (recordingOver == model::RecordOver::tape ? ", Tape (replaces what it covers)" : ", Lanes (keeps every take)");
        juce::String where = " onto " + juce::String::fromUTF8 (target->name.c_str());
        if (recordingNoteTrack != target->id)
            where << ", notes onto " << juce::String::fromUTF8 (song.findTrack (recordingNoteTrack)->name.c_str());
        setMessage ("Recording " + what + where
                    + (recordingAudio || ! wantAudio ? juce::String() : " (no audio input: " + juce::String::fromUTF8 (started.message().c_str()) + ")") + "...");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::setCountIn (model::CountIn c)
    {
        countInSetting = c;
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::togglePunch()
    {
        punch = ! punch;
        if (punch && song.loopEnabled)
        {
            checkpoint();
            song.loopEnabled = false;   // Loop and Punch exclude each other (ADR-0034)
            changed();
        }
        setMessage (punch ? juce::String ("Punch on (loop off): recording keeps only what you play inside the range")
                          : juce::String ("Punch off"));
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::setRecordOver (model::RecordOver mode)
    {
        if (recordOverSetting == mode)
            return;
        recordOverSetting = mode;
        setMessage (mode == model::RecordOver::tape  ? "Recording over clips: Tape. The new recording replaces what it covers"
                    : mode == model::RecordOver::lanes ? "Recording over clips: Lanes. Every recording gets its own lane under the track"
                                                       : "Recording over clips: Layer. The old and the new clip both play");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    bool Studio::takeLanesShown (const model::Track& t) const
    {
        if (t.takeGroups.empty())
            return false;
        const auto choice = takeLanesChoice.find (t.id);
        return choice != takeLanesChoice.end() ? choice->second : recordOverSetting == model::RecordOver::lanes;
    }

    void Studio::setTakeLanesShown (model::Id trackId, bool shown)
    {
        takeLanesChoice[trackId] = shown;
        listeners.call ([] (Listener& l) { l.projectChanged(); });   // the rows move
    }

    bool Studio::showTakeNotes (model::Id trackId, model::Id groupId, model::Id takeId)
    {
        const auto* group = model::findTakeGroup (song, trackId, groupId);
        const auto* take = group != nullptr ? group->findTake (takeId) : nullptr;
        if (take == nullptr)
            return false;
        for (const auto& c : take->clips)
            if (c.kind == model::ClipKind::pattern && song.findPattern (c.patternId) != nullptr)
            {
                const auto pattern = c.patternId;
                selectPattern (pattern);
                selectInstrument (model::patterns::instrumentWithNotes (song, pattern, instrumentSel));
                return true;
            }
        return false;
    }

    bool Studio::useTake (model::Id trackId, model::Id groupId, double from, double to, model::Id takeId)
    {
        const auto* group = model::findTakeGroup (song, trackId, groupId);
        const auto* take = group != nullptr ? group->findTake (takeId) : nullptr;
        if (take == nullptr)
            return false;
        const auto name = juce::String::fromUTF8 (take->name.c_str());
        const auto spans = model::recordedSpans (*take, std::max (from, group->fromBeat), std::min (to, group->toBeat));
        const auto before = song;
        if (! model::setCompWhereRecorded (song, trackId, groupId, from, to, takeId))
        {
            setMessage (name + " has nothing recorded there");
            return false;
        }
        checkpointFrom (before);
        showTakeNotes (trackId, groupId, takeId);
        const auto bpb = song.beatsPerBar();
        const auto bar = [bpb] (double beat) { return juce::String (beat / bpb + 1.0, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."); };
        setMessage (name + " plays from bar " + bar (spans.front().first) + " to bar " + bar (spans.back().second));
        return true;
    }

    bool Studio::removeTake (model::Id trackId, model::Id groupId, model::Id takeId)
    {
        const auto* group = model::findTakeGroup (song, trackId, groupId);
        const auto* take = group != nullptr ? group->findTake (takeId) : nullptr;
        if (take == nullptr)
            return false;
        const auto name = juce::String::fromUTF8 (take->name.c_str());
        const auto before = song;
        if (! model::deleteTake (song, trackId, groupId, takeId))
            return false;
        checkpointFrom (before);
        setMessage ("Deleted " + name + " (Ctrl+Z brings it back)");
        return true;
    }

    void Studio::setPunchRolls (int preRollBars, int postRollBars)
    {
        preRoll = std::clamp (preRollBars, 0, 4);
        postRoll = std::clamp (postRollBars, 0, 4);
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::preparePunchSession (model::Id trackId, model::Id groupId, double fromBeat, double toBeat)
    {
        punchState.active = (trackId != model::invalidId && groupId != model::invalidId);
        punchState.trackId = trackId;
        punchState.groupId = groupId;
        punchState.fromBeat = std::max (0.0, std::min (fromBeat, toBeat));
        punchState.toBeat = std::max (punchState.fromBeat, std::max (fromBeat, toBeat));
        punchState.candidateTakeId = model::invalidId;
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    core::Result Studio::startConfirmedPunchRecord()
    {
        if (isRecording())
            return core::Result::failure ("Recording is already running.");
        if (! punchState.active)
            return core::Result::failure ("Select a punch range in Takes first.");
        auto* track = song.findTrack (punchState.trackId);
        auto* grp = model::findTakeGroup (song, punchState.trackId, punchState.groupId);
        if (track == nullptr || grp == nullptr)
            return core::Result::failure ("The punch target track or take group no longer exists.");

        const auto check = model::validatePunchRange (song, *grp, punchState.fromBeat, punchState.toBeat, preRoll);
        if (! check.valid)
            return core::Result::failure (check.reason);
        if (track->input.none())
            return core::Result::failure ("Choose a valid audio input for this track before recording.");

        punch = true;
        song.loopEnabled = false;
        song.loopStartBeat = check.clampedFromBeat;
        song.loopEndBeat = check.clampedToBeat;
        selectTrack (track->id);
        for (auto& t : song.tracks)
            t.armed = (t.id == track->id);
        changed();

        toggleRecord();
        if (! isRecording())
            return core::Result::failure (message.toStdString());
        return core::Result::success();
    }

    bool Studio::keepPunchTake()
    {
        if (! punchState.active || punchState.candidateTakeId == model::invalidId)
            return false;
        const auto before = song;
        if (! model::applyCompChoice (song, punchState.trackId, punchState.groupId,
                                      punchState.fromBeat, punchState.toBeat, punchState.candidateTakeId,
                                      true, "Before punch"))
            return false;
        checkpointFrom (before);
        punchState = {};
        setMessage ("Kept punch replacement in comp (old comp saved as 'Before punch')");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
        return true;
    }

    void Studio::retryPunchTake()
    {
        if (! punchState.active)
            return;
        punchState.candidateTakeId = model::invalidId;
        setMessage ("Punch range preserved — confirm input and press Record to retry");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::cancelPunchSession (bool discardUnkeptTake)
    {
        if (discardUnkeptTake && punchState.active && punchState.candidateTakeId != model::invalidId)
        {
            const auto before = song;
            if (model::deleteTake (song, punchState.trackId, punchState.groupId, punchState.candidateTakeId))
                checkpointFrom (before);
        }
        punchState = {};
        setMessage ("Punch cancelled — previous comp preserved");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::setRecordOffsetMs (double ms)
    {
        recordOffset = std::isfinite (ms) ? std::clamp (ms, -500.0, 500.0) : 0.0;
    }

    double Studio::recordLatencySeconds() const
    {
        const auto status = audio.deviceStatus();
        const auto driver = status.sampleRate > 0.0
            ? (status.reportedInputLatencySamples + status.reportedOutputLatencySamples) / status.sampleRate
            : 0.0;
        return driver + recordOffset / 1000.0;
    }

    void Studio::setLoopInAtPlayhead()
    {
        const auto at = std::max (0.0, playhead());
        checkpoint();
        song.loopStartBeat = at;
        if (song.loopEndBeat <= at + 1.0e-6)
            song.loopEndBeat = at + song.beatsPerBar();
        changed();
        setMessage ("Loop in set at the playhead");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::setLoopOutAtPlayhead()
    {
        const auto at = playhead();
        if (at <= 1.0e-6)
        {
            setMessage ("Move the playhead past the start to set the loop out.");
            return;
        }
        checkpoint();
        song.loopEndBeat = at;
        if (song.loopStartBeat >= at - 1.0e-6)
            song.loopStartBeat = std::max (0.0, at - song.beatsPerBar());
        changed();
        setMessage ("Loop out set at the playhead");
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::setTrackInput (model::Id trackId, model::TrackInput input)
    {
        auto* track = song.findTrack (trackId);
        if (track == nullptr || track->input == input)
            return;
        checkpoint();
        track->input = input;
        changed();
    }

    std::vector<std::string> Studio::inputNames() const
    {
        return audio.deviceStatus().inputNames;
    }

    std::vector<std::string> Studio::outputNames() const
    {
        std::vector<std::string> names;
        if (auto* dev = const_cast<engine::JuceAudioEngine&> (audio).deviceManager().getCurrentAudioDevice())
        {
            for (const auto& s : dev->getOutputChannelNames())
                names.push_back (s.toStdString());
        }
        return names;
    }

    void Studio::setTrackMonitor (model::Id trackId, model::InputMonitor mode)
    {
        auto* track = song.findTrack (trackId);
        if (track == nullptr || track->monitor == mode)
            return;
        checkpoint();
        track->monitor = mode;
        changed();
    }

    void Studio::drainRecordedMidi()
    {
        std::vector<engine::ProjectPlayer::CapturedMidi> fresh;
        audio.projectPlayer().takeCapturedMidi (fresh);
        for (const auto& e : fresh)
        {
            recordedMidi.push_back ({ e.beat, e.data[0], e.data[1], e.data[2], e.pass });
            if ((e.data[0] & 0xe0) == 0x80 && live.midi.size() < 20000)   // note on and off, for the preview
                live.midi.push_back (recordedMidi.back());
        }
    }

    void Studio::updateLivePreview()
    {
        const auto beat = playhead();
        if (! live.peaks.empty() && beat < live.peaks.back().first - 1.0e-6)
        {
            live.ghost = std::move (live.peaks);   // the loop wrapped: the pass just played goes faint
            live.peaks.clear();
        }
        const auto peak = audio.inputPeak();
        if (recordingAudio && beat >= recordMidiFrom && live.peaks.size() < 100000)
            live.peaks.emplace_back (beat, std::max (peak.left, peak.right));

        // Punch with a post-roll: stop by itself once the roll after the punch-out has played.
        if (recordPunch && ! song.loopEnabled && isPlaying()
            && beat >= song.loopEndBeat + postRoll * song.beatsPerBar())
            stop();
    }

    void Studio::finishRecording()
    {
        if (patternRecording)
        {
            finishPatternRecording();
            return;
        }
        if (recordingAudio)
            audio.stopRecording();
        drainRecordedMidi();
        audio.projectPlayer().setMidiCapture (false);
        const auto trackId = recordingTrack;
        const auto noteTrackId = song.findTrack (recordingNoteTrack) != nullptr ? recordingNoteTrack : trackId;
        recordingTrack = recordingNoteTrack = model::invalidId;
        live = {};
        const auto endBeat = playhead();

        const auto status = audio.deviceStatus();
        const auto bps = song.tempoAt (endBeat) / 60.0;   // latency is short: the tempo where recording stopped

        // Loop recording (the loop wrapped at least once) and punch recording make takes.
        const bool looping = song.loopEnabled && song.loopEndBeat > song.loopStartBeat;
        const auto wraps = looping ? static_cast<int> (audio.projectPlayer().loopCount()) : 0;
        if (wraps > 0 || recordPunch)
        {
            finishAsTakes (trackId, noteTrackId, endBeat, wraps);
            return;
        }

        // MIDI: shift by the output latency (you play to what you hear, which is that late),
        // wrap positions that ran past a loop end, then pair notes into a pattern take.
        std::vector<model::RecordedNote> notes;
        std::vector<model::RecordedControl> controls;   // mod wheel, pedal, bend ... played with the notes
        double loopEnd = 0.0;
        if (recordingInstrument != model::invalidId && ! recordedMidi.empty())
        {
            const auto outLatencyBeats = status.sampleRate > 0.0 ? status.reportedOutputLatencySamples / status.sampleRate * bps : 0.0;
            if (looping)
                loopEnd = song.loopEndBeat;
            for (auto& e : recordedMidi)
            {
                e.beat = std::max (0.0, e.beat - outLatencyBeats);
                if (looping && e.beat >= song.loopEndBeat)
                    e.beat = song.loopStartBeat + std::fmod (e.beat - song.loopStartBeat, song.loopEndBeat - song.loopStartBeat);
            }
            notes = model::pairNotes (recordedMidi, endBeat, loopEnd);
            std::vector<model::NoteDetail> details;   // 16-bit velocity and per-note detail from MIDI 2.0 (ADR-0104)
            audio.drainNoteDetails (details);
            model::applyNoteDetails (notes, details);
            model::quantizeRecorded (notes, inputGrid);
            controls = model::controlsFrom (recordedMidi);
        }
        recordedMidi.clear();

        // Audio: keep it only if something was actually heard (above -60 dBFS).
        std::shared_ptr<const engine::AudioAsset> asset;
        double latencySeconds = 0.0, seconds = 0.0, audioStart = 0.0;
        const auto path = recordingFile.getFullPathName().toStdString();
        if (recordingAudio)
        {
            audioStart = audio.recordingStartBeat();
            if (audioStart <= engine::EngineProcessor::noRecordStart)
                audioStart = recordStartFallback;
            asset = audio.projectPlayer().loadAudio (path);
            if (asset != nullptr && asset->buffer.getMagnitude (0, asset->buffer.getNumSamples()) < 0.001f)
                asset.reset();
            if (asset != nullptr && asset->buffer.getNumSamples() > 0)
            {
                // Latency compensation: skip what the round trip delayed (the driver's report plus
                // the user's recording offset); a negative total moves the clip later instead.
                const auto place = model::placeRecordedAudio (song, audioStart, recordLatencySeconds());
                audioStart = place.startBeat;
                latencySeconds = place.fileOffsetSeconds;
                seconds = asset->lengthSeconds() - latencySeconds;

                // Keep only what lies after the count-in.
                const auto keepFrom = recordMidiFrom;
                if (audioStart < keepFrom)
                {
                    const auto skip = song.secondsBetween (audioStart, keepFrom);
                    latencySeconds += skip;
                    seconds -= skip;
                    audioStart = keepFrom;
                }
                if (seconds < 0.05)
                    asset.reset();
            }
            else
            {
                asset.reset();
            }
            if (asset == nullptr)
                recordingFile.deleteFile();   // silent or empty: nothing to keep
        }

        if (asset == nullptr && notes.empty())
        {
            setMessage (withMidiWarning ("Nothing was recorded (no notes and no sound), so nothing was added."));
            return;
        }

        checkpoint();   // audio and notes together are one undo step
        juce::StringArray made;
        model::Id select = model::invalidId;
        struct Part { model::Id track; std::vector<model::Id> clips; double from, to; };   // what this recording covers, per track
        std::vector<Part> parts;
        if (asset != nullptr)
        {
            const auto clipId = song.addAudioClip (trackId, path, audioStart, song.beatsForSeconds (audioStart, seconds));
            if (auto* clip = song.findClip (clipId))
            {
                clip->audioOffsetSeconds = latencySeconds;
                parts.push_back ({ trackId, { clipId }, clip->startBeat, clip->endBeat() });
            }
            select = clipId;
            made.add (juce::String (seconds, 1) + " s of audio");
        }
        if (! notes.empty())
        {
            int takes = 0;
            for (const auto& p : song.patterns)
                if (juce::String::fromUTF8 (p.name.c_str()).startsWith ("Take "))
                    ++takes;
            const auto takeFrom = std::min (recordMidiFrom, notes.front().startBeat);
            model::clearEmptyClips (song, noteTrackId, takeFrom, endBeat);
            const auto take = model::addRecordedTake (song, noteTrackId, recordingInstrument, notes, takeFrom, endBeat,
                                                      "Take " + std::to_string (takes + 1));
            model::addRecordedControls (song, take, recordingInstrument, controls);
            if (parts.empty() || noteTrackId != trackId)
                parts.push_back ({ noteTrackId, take.clips, takeFrom, endBeat });
            else
            {
                auto& part = parts.front();
                part.clips.insert (part.clips.end(), take.clips.begin(), take.clips.end());
                part.from = std::min (part.from, takeFrom);
                part.to = std::max (part.to, endBeat);
            }
            if (! take.clips.empty())
            {
                select = take.clips.front();
                patternSel = take.patterns.front();
            }
            made.add (juce::String (take.notes) + (take.notes == 1 ? " note" : " notes"));
        }

        // Tape and Lanes (ADR-0218): when the recording met something, take its clips off the
        // track again and put them back by the mode's rule. On empty track they stay as they are.
        model::Id placedOn = model::invalidId;
        for (const auto& part : parts)
        {
            if (recordingOver == model::RecordOver::layer)
                break;
            auto& clips = song.findTrack (part.track)->clips;
            const auto isNew = [&part] (const model::Clip& c) { return std::find (part.clips.begin(), part.clips.end(), c.id) != part.clips.end(); };
            const auto middle = std::stable_partition (clips.begin(), clips.end(), [&isNew] (const auto& c) { return ! isNew (c); });
            std::vector<model::Clip> recorded (middle, clips.end());
            clips.erase (middle, clips.end());
            if (! model::recordsOver (song, part.track, part.from, part.to, recorded))
                clips.insert (clips.end(), recorded.begin(), recorded.end());
            else if (placeRecordedOver (part.track, part.from, part.to, recorded))
                placedOn = part.track;
        }
        if (placedOn != model::invalidId)
        {
            changed();
            selectTrack (placedOn);
            setMessage ("Recorded " + made.joinIntoString (" and ")
                        + (recordingOver == model::RecordOver::tape ? ", replacing what was there (Ctrl+Z brings it back)"
                                                                    : ". Every take has its own lane under the track; drag across a lane to use it there"));
            return;
        }
        changed();
        if (select != model::invalidId)
            selectClip (select);
        setMessage ("Recorded " + made.joinIntoString (" and "));
    }

    bool Studio::placeRecordedOver (model::Id trackId, double from, double to, const std::vector<model::Clip>& recorded)
    {
        bool placed = false;
        if (recordingOver == model::RecordOver::tape)
            placed = model::recordTape (song, trackId, from, to, recorded);
        else
        {
            model::Take take;
            take.name = "Take " + std::to_string (std::max (model::takesOver (song, trackId, from, to), 1) + 1);   // the first is the original
            take.clips = recorded;
            placed = model::recordLanes (song, trackId, from, to, { std::move (take) }).groupId != model::invalidId;
            if (placed)
                takeLanesChoice[trackId] = true;   // show where the recording went
        }
        if (! placed)   // too short to place: never lose a recording
        {
            auto& clips = song.findTrack (trackId)->clips;
            clips.insert (clips.end(), recorded.begin(), recorded.end());
        }
        changed();
        return placed;
    }

    void Studio::finishAsTakes (model::Id audioTrackId, model::Id noteTrackId, double endBeat, int wraps)
    {
        const auto status = audio.deviceStatus();
        const auto from = song.loopStartBeat, to = song.loopEndBeat;
        const auto bps = song.tempoAt (from) / 60.0;   // loop takes assume the loop's starting tempo (ADR-0033)
        const bool looping = wraps > 0;

        // MIDI: one set of notes per pass (latency moves events earlier, maybe into the pass before).
        std::map<int, std::vector<model::RecordedNote>> midiPasses;
        std::map<int, std::vector<model::RecordedControl>> controlPasses;
        if (recordingInstrument != model::invalidId && ! recordedMidi.empty())
        {
            const auto outLatencyBeats = status.sampleRate > 0.0 ? status.reportedOutputLatencySamples / status.sampleRate * bps : 0.0;
            std::vector<model::MidiEventAt> events;
            for (auto e : recordedMidi)
            {
                e.beat = std::max (0.0, e.beat - outLatencyBeats);
                if (! looping && e.beat >= to)
                    continue;   // a punch ends at the punch-out
                events.push_back (e);
            }
            controlPasses = model::controlsByPass (events, from, to);
            midiPasses = model::notesByPass (std::move (events), from, to, endBeat, wraps);
            for (auto& [pass, notes] : midiPasses)
                model::quantizeRecorded (notes, inputGrid);
        }
        recordedMidi.clear();

        // Audio: one slice of the file per pass, if anything was heard.
        std::vector<model::PassSlice> allAudio;
        double latencySeconds = 0.0;
        const auto path = recordingFile.getFullPathName().toStdString();
        if (recordingAudio)
        {
            auto fileStart = audio.recordingStartBeat();
            if (fileStart <= engine::EngineProcessor::noRecordStart)
                fileStart = recordStartFallback;
            const auto asset = audio.projectPlayer().loadAudio (path);
            if (asset != nullptr && asset->buffer.getNumSamples() > 0
                && asset->buffer.getMagnitude (0, asset->buffer.getNumSamples()) >= 0.001f)
            {
                const auto place = model::placeRecordedAudio (song, fileStart, recordLatencySeconds());
                fileStart = place.startBeat;
                latencySeconds = place.fileOffsetSeconds;
                const auto fileBeats = (asset->lengthSeconds() - latencySeconds) * bps;
                allAudio = model::slicePasses (fileStart, fileBeats, from, to, looping, song.tempoAt (from));
            }
            if (allAudio.empty())
                recordingFile.deleteFile();
        }

        if (allAudio.empty() && midiPasses.empty())
        {
            setMessage (withMidiWarning ("Nothing was recorded inside the loop range, so nothing was added."));
            return;
        }

        checkpoint();   // every take of this recording is one undo step
        if (! midiPasses.empty())
            model::clearEmptyClips (song, noteTrackId, from, to);
        if (audioTrackId == noteTrackId || allAudio.empty() || midiPasses.empty())
        {
            placeTakes (allAudio.empty() ? noteTrackId : audioTrackId, endBeat, wraps, allAudio, midiPasses, controlPasses, latencySeconds);
            return;
        }
        // Sound and notes on tracks of their own (ADR-0219): takes on each.
        placeTakes (audioTrackId, endBeat, wraps, allAudio, {}, {}, latencySeconds);
        placeTakes (noteTrackId, endBeat, wraps, {}, midiPasses, controlPasses, latencySeconds);
    }

    void Studio::placeTakes (model::Id trackId, double endBeat, int wraps, const std::vector<model::PassSlice>& audioPasses,
                             const std::map<int, std::vector<model::RecordedNote>>& midiPasses,
                             std::map<int, std::vector<model::RecordedControl>> controlPasses, double latencySeconds)
    {
        const auto from = song.loopStartBeat, to = song.loopEndBeat;
        const bool looping = wraps > 0;
        const auto path = recordingFile.getFullPathName().toStdString();
        const auto* existing = model::takeGroupAt (song, trackId, from, to);
        const auto firstNumber = recordingOver == model::RecordOver::lanes && ! punchState.active
                                   ? model::takesOver (song, trackId, from, to) + 1   // Lanes also joins groups of another range
                                   : existing != nullptr ? static_cast<int> (existing->takes.size()) + 1 : 1;

        // A take per pass, holding that pass's audio slice and MIDI pattern.
        std::map<int, model::Take> byPass;
        for (const auto& slice : audioPasses)
        {
            model::Clip c;
            c.kind = model::ClipKind::audio;
            c.audioFile = path;
            c.startBeat = slice.fromBeat;
            c.lengthBeats = slice.toBeat - slice.fromBeat;
            c.audioOffsetSeconds = latencySeconds + slice.fileSeconds;
            byPass[slice.pass].clips.push_back (c);
        }
        int notes = 0;
        std::map<int, std::vector<model::Id>> patternsByPass;
        for (const auto& [pass, list] : midiPasses)
        {
            // Build the pattern through the usual take path, then move its clips into the take.
            const auto made = model::addRecordedTake (song, trackId, recordingInstrument, list, from, to, "Take");
            model::addRecordedControls (song, made, recordingInstrument, controlPasses[pass]);
            auto& clips = song.findTrack (trackId)->clips;
            for (const auto clipId : made.clips)
                if (const auto it = std::find_if (clips.begin(), clips.end(), [clipId] (const auto& c) { return c.id == clipId; });
                    it != clips.end())
                {
                    byPass[pass].clips.push_back (*it);
                    clips.erase (it);
                }
            patternsByPass[pass] = made.patterns;
            notes += made.notes;
        }

        // Number the takes in pass order; their patterns carry the same name.
        std::vector<model::Take> takes;
        for (auto& [pass, take] : byPass)
        {
            const auto name = "Take " + std::to_string (firstNumber + static_cast<int> (takes.size()));
            take.name = name;
            for (const auto pid : patternsByPass[pass])
                if (auto* p = song.findPattern (pid))
                    p->name = name;
            takes.push_back (std::move (take));
        }
        const auto count = static_cast<int> (takes.size());

        // Punch Assistant (P3-F02): append new take into existing group WITHOUT replacing active comp
        // until the singer explicitly clicks Keep!
        if (punchState.active && punchState.trackId == trackId && ! takes.empty())
        {
            auto take = std::move (takes.front());
            take.name = "Punch " + std::to_string (firstNumber);
            const auto added = model::addTakePreservingComp (song, trackId, from, to, std::move (take));
            changed();
            selectTrack (trackId);
            if (added.takeId != model::invalidId)
            {
                punchState.groupId = added.groupId;
                punchState.candidateTakeId = added.takeId;
                setMessage ("Punch take recorded — use Compare, Retry, Keep or Cancel in Takes (existing comp preserved)");
            }
            return;
        }

        // Stopped part way through the last loop pass: the full pass before it keeps playing.
        // A last pass that caught nothing made no take, so the newest take is a full pass.
        const bool lastIsPartial = looping && endBeat < to - 1.0e-3 && count > 1 && byPass.rbegin()->first >= wraps;

        // The piano roll shows the notes that will play.
        for (const auto& c : takes[takes.size() - (lastIsPartial ? 2 : 1)].clips)
            if (c.kind == model::ClipKind::pattern)
            {
                patternSel = c.patternId;
                break;
            }

        if (recordingOver != model::RecordOver::layer)
        {
            // Tape and Lanes (ADR-0218) cover only what was recorded, so a punch stopped early
            // leaves the rest of the range alone.
            const bool tape = recordingOver == model::RecordOver::tape;
            const auto& playing = takes[takes.size() - (lastIsPartial ? 2 : 1)];
            double a = looping ? from : std::max (from, recordMidiFrom), b = looping ? to : std::min (to, endBeat);
            if (tape || ! looping)
            {
                double audioFrom = to, audioTo = from;
                for (const auto& c : playing.clips)
                    if (c.kind == model::ClipKind::audio)
                    {
                        audioFrom = std::min (audioFrom, c.startBeat);
                        audioTo = std::max (audioTo, c.endBeat());
                    }
                if (audioTo > audioFrom)
                {
                    a = audioFrom;
                    b = audioTo;
                }
            }
            const bool placed = tape ? model::recordTape (song, trackId, a, b, playing.clips)
                                     : model::recordLanes (song, trackId, a, b, takes, lastIsPartial).groupId != model::invalidId;
            if (placed)
            {
                if (! tape)
                    takeLanesChoice[trackId] = true;
                changed();
                selectTrack (trackId);
                setMessage (tape ? juce::String (looping ? "Recorded over the loop: the last full pass replaced what was there (Ctrl+Z brings it back)"
                                                         : "Punched in, replacing what was there (Ctrl+Z brings it back)")
                                 : "Recorded " + juce::String (count) + (count == 1 ? " take" : " takes")
                                       + ". Every take has its own lane under the track; drag across a lane to use it there");
                return;
            }
        }

        // Audio takes replace plain audio the track had in the range (the files stay; undo restores it).
        if (! audioPasses.empty())
            model::clearAudioRange (song, trackId, from, to);
        const auto group = model::addTakes (song, trackId, from, to, std::move (takes), lastIsPartial);
        changed();
        (void) group;
        selectTrack (trackId);

        juce::String text;
        text << "Recorded " << count << (count == 1 ? " take" : " takes");
        if (! audioPasses.empty() && notes > 0)
            text << " of audio and MIDI (" << notes << " notes)";
        else if (notes > 0)
            text << " of MIDI (" << notes << " notes)";
        else
            text << " of audio";
        text << (lastIsPartial ? ". The last full pass plays; open Takes to comp the best parts."
                               : ". The newest plays; open Takes to comp the best parts.");
        setMessage (text);
    }

    // MIDI files ------------------------------------------------------------------------
    core::Result Studio::importAudio (const juce::File& file, double atBeat, model::Id trackId)
    {
        const auto path = file.getFullPathName().toStdString();
        const auto asset = audio.projectPlayer().loadAudio (path);
        if (asset == nullptr || asset->lengthSeconds() <= 0.0)
        {
            const auto text = "Cannot read audio file: " + file.getFileName();
            setMessage (text);
            return core::Result::failure (text.toStdString());
        }
        checkpoint();
        bool onMaster = false;
        if (song.findTrack (trackId) == nullptr)
        {
            const auto name = file.getFileNameWithoutExtension().toStdString();
            // An empty "Audio N" track from the new-song template takes the file first, so its
            // channel is used rather than left idle while the import runs out of channels.
            trackId = model::routing::emptyTemplateTrack (song);
            if (trackId != model::invalidId)
                (void) model::routing::renameTrack (song, trackId, name);
            else
            {
                trackId = song.addTrack (name);
                onMaster = model::routing::giveTrackChannel (song, trackId) < 0;   // its own mixer strip (ADR-0056)
            }
        }
        const auto lengthBeats = song.beatsForSeconds (std::max (0.0, atBeat), asset->lengthSeconds());
        const auto clip = song.addAudioClip (trackId, path, std::max (0.0, atBeat), lengthBeats);
        changed();
        selectTrack (trackId);
        selectClip (clip);
        audioImported (clip, asset);
        if (onMaster)
            setMessage ("Added " + file.getFileName() + " on the master: the mixer is full (" + juce::String (model::Project::maxMixerChannels - 1)
                        + " channels), so it has no channel of its own. Remove unused tracks or instruments to free one.");
        else
            setMessage ("Added " + file.getFileName() + " (" + juce::String (asset->lengthSeconds(), 1) + " s)");
        return core::Result::success();
    }

    bool Studio::engineRunning() const
    {
        return audio.deviceManager().getCurrentAudioDevice() != nullptr;
    }

    void Studio::setEngineRunning (bool on)
    {
        auto& devices = audio.deviceManager();
        if (on == engineRunning())
            return;
        if (! on)
        {
            if (isRecording())
                finishRecording();
            audio.projectPlayer().stop();
            devices.closeAudioDevice();   // releases the device for other apps (exclusive mode too)
            setMessage ("Audio engine off: the audio device is free for other apps");
        }
        else
        {
            devices.restartLastAudioDevice();
            setMessage (engineRunning() ? "Audio engine on" : "Audio engine could not reopen the device: choose one in Setup > Audio");
        }
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    bool Studio::generalMidiAvailable() const
    {
        std::string noSounds;
        return engine::soundFontAvailable ({}, noSounds);
    }

    core::Result Studio::importMidi (const juce::File& file, double atBeat, MidiImportOptions options)
    {
        auto before = song;
        const auto mixerBefore = song.mixer.size();
        MidiImportResult info;
        options.generalMidi = generalMidiAvailable();
        auto result = importMidiFile (file, song, atBeat, info, options);
        if (result.failed())
        {
            song = std::move (before);   // nothing half-imported
            attachToSong();
            pushToEngine();
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
            return result;
        }
        checkpointFrom (std::move (before));
        autoChainNewChannels (mixerBefore);   // inside the import's undo step
        juce::String text = "Imported " + file.getFileName() + ": " + juce::String (info.tracks) + (info.tracks == 1 ? " track, " : " tracks, ")
                          + juce::String (info.patterns) + (info.patterns == 1 ? " pattern, " : " patterns, ")
                          + juce::String (info.notes) + " notes";
        if (info.controlPoints > 0)
            text << " and " << info.controlPoints << " controller moves";
        if (info.tempoAdopted)
            text << ", tempo " << juce::String (song.bpm, 1) << " BPM from the file";
        else if (info.fileBpm > 0.0 && std::abs (info.fileBpm - song.bpm) > 0.01)
            text << " (the file was " << juce::String (info.fileBpm, 1) << " BPM; the song keeps its tempo)";
        if (info.skippedDrumNotes > 0)
            text << ". " << info.skippedDrumNotes << " percussion notes have no built-in sound and were skipped";
        setMessage (text);
        return result;
    }

    core::Result Studio::importMidiPlan (const juce::File& file, const MidiImportPlan& plan,
                                         const MidiImportPlanRequest& request, MidiImportResult* outResult)
    {
        if (! plan.valid || ! plan.payload)
        {
            const auto err = core::Result::failure (plan.blockers.empty() ? "MIDI import plan is not valid." : plan.blockers.front());
            setMessage (juce::String::fromUTF8 (err.message().c_str()));
            return err;
        }

        // Revalidate source file hasn't changed on disk since preview was computed.
        if (file != juce::File())
        {
            MidiScan freshScan;
            if (const auto sr = scanMidiFile (file, freshScan); sr.failed())
            {
                setMessage (juce::String::fromUTF8 (sr.message().c_str()));
                return sr;
            }
            if (freshScan.scanId != plan.scan.scanId || freshScan.fileSizeBytes != plan.scan.fileSizeBytes)
            {
                const auto stale = core::Result::failure ("The MIDI file changed on disk since preview. Please refresh and confirm again.");
                setMessage (juce::String::fromUTF8 (stale.message().c_str()));
                return stale;
            }
        }

        auto before = song;
        const auto mixerBefore = song.mixer.size();
        MidiImportResult info;
        auto req = request;
        req.generalMidi = generalMidiAvailable();
        auto result = applyMidiImportPlan (song, plan, req, info);
        if (result.failed())
        {
            song = std::move (before);
            attachToSong();
            pushToEngine();
            setMessage (juce::String::fromUTF8 (result.message().c_str()));
            return result;
        }

        checkpointFrom (std::move (before));
        if (song.mixer.size() > mixerBefore)
            autoChainNewChannels (mixerBefore);

        if (info.selectedClipId != model::invalidId)
            selectClip (info.selectedClipId);
        if (info.selectedPatternId != model::invalidId)
            selectPattern (info.selectedPatternId);
        if (info.selectedInstrumentId != model::invalidId)
            selectInstrument (info.selectedInstrumentId);

        if (outResult != nullptr)
            *outResult = info;

        juce::String text = juce::String::fromUTF8 (info.summary.c_str());
        if (text.isEmpty())
            text = "Imported " + juce::String (info.notes) + " notes";
        if (info.tempoAdopted)
            text << " · tempo " << juce::String (song.bpm, 1) << " BPM";
        setMessage (text);
        return result;
    }

    // Track freeze ---------------------------------------------------------------------
    juce::File Studio::freezeFolder()
    {
        return SessionRecovery::defaultFolder().getSiblingFile ("Freeze");
    }

    core::Result Studio::freezeTrack (model::Id trackId)
    {
        const ScopedRenderJob renderGuard (&activeRenderJobs);
        auto* track = song.findTrack (trackId);
        if (track == nullptr)
            return core::Result::failure ("That track no longer exists.");

        syncPluginStates();   // the offline instruments must sound like the live ones
        const auto status = audio.deviceStatus();
        const auto rate = status.isOpen && status.sampleRate > 0.0 ? status.sampleRate : 48000.0;

        juce::MouseCursor::showWaitCursor();
        const auto rendered = engine::renderFrozenStems (song, trackId, rate, freezeFolder(), 4.0, {}, offlinePluginLoadPolicy());
        juce::MouseCursor::hideWaitCursor();
        if (! rendered.ok())
        {
            setMessage (juce::String::fromUTF8 (rendered.error.c_str()));
            return core::Result::failure (rendered.error);
        }

        checkpoint();
        track = song.findTrack (trackId);
        track->frozen = true;
        track->frozenSignature = song.freezeSignature (*track);
        track->frozenStems = rendered.stems;
        changed();
        setMessage ("Froze " + juce::String::fromUTF8 (track->name.c_str()) + " ("
                    + juce::String (rendered.seconds, 1) + " s). Its instruments now rest unless you play them");
        return core::Result::success();
    }

    core::Result Studio::bounceTrack (model::Id trackId)
    {
        const ScopedRenderJob renderGuard (&activeRenderJobs);
        const auto* source = song.findTrack (trackId);
        if (source == nullptr)
            return core::Result::failure ("That track no longer exists.");
        if (! source->hasPatternClips())
        {
            setMessage ("Nothing to bounce: the track has no MIDI clips");
            return core::Result::failure ("The track has no MIDI clips.");
        }

        syncPluginStates();
        const auto status = audio.deviceStatus();
        const auto rate = status.isOpen && status.sampleRate > 0.0 ? status.sampleRate : 48000.0;
        const auto folder = recordingsFolder().getChildFile ("Bounces");
        if (! folder.createDirectory())
            return core::Result::failure ("Cannot create " + folder.getFullPathName().toStdString());

        juce::MouseCursor::showWaitCursor();
        const auto rendered = engine::renderFrozenStems (song, trackId, rate, folder, 2.0, {}, offlinePluginLoadPolicy());
        juce::MouseCursor::hideWaitCursor();
        if (! rendered.ok())
        {
            setMessage (juce::String::fromUTF8 (rendered.error.c_str()));
            return core::Result::failure (rendered.error);
        }

        checkpoint();
        const auto sourceName = song.findTrack (trackId)->name;
        auto insertAt = song.blockEnd (song.trackIndex (trackId));
        model::Id last = model::invalidId;
        for (const auto& stem : rendered.stems)
        {
            const auto asset = audio.projectPlayer().loadAudio (stem.file);
            const auto seconds = asset != nullptr ? asset->lengthSeconds() : 0.0;
            const auto name = sourceName + " (audio" + (rendered.stems.size() > 1 ? ", ch " + std::to_string (stem.channel) : std::string()) + ")";
            const auto id = song.addTrack (name, model::TrackKind::audio);
            auto* t = song.findTrack (id);
            const auto* src = song.findTrack (trackId);
            t->mixerChannel = stem.channel;
            t->colour = src->colour;
            t->folder = src->folder;
            (void) song.addAudioClip (id, stem.file, stem.startBeat, std::max (0.25, song.beatsForSeconds (stem.startBeat, seconds)));
            song.moveTrackBlock (id, insertAt++);
            last = id;
        }
        song.findTrack (trackId)->muted = true;   // so the bounce does not double it
        changed();
        if (last != model::invalidId)
            selectTrack (last);
        setMessage ("Bounced " + juce::String::fromUTF8 (sourceName.c_str()) + " to audio (" + juce::String (rendered.seconds, 1)
                    + " s); the original is muted");
        return core::Result::success();
    }

    void Studio::unfreezeTrack (model::Id trackId)
    {
        auto* track = song.findTrack (trackId);
        if (track == nullptr || (! track->frozen && track->frozenStems.empty()))
            return;
        checkpoint();
        track->frozen = false;
        track->frozenSignature = 0;
        track->frozenStems.clear();
        changed();
        setMessage ("Unfroze " + juce::String::fromUTF8 (track->name.c_str()));
    }

    core::Result Studio::exportWav (const juce::File& target, double sampleRate)
    {
        if (isPitchTuneRendering())
        {
            setMessage ("Vocal PitchTune is still rendering edits — wait a moment before exporting.");
            return core::Result::failure ("Wait for Vocal PitchTune to finish rendering before exporting.");
        }
        const ScopedRenderJob renderGuard (&activeRenderJobs);
        // 24-bit WAV of the loop range (when Loop is on) or the whole song, plus a 2 s tail.
        ExportOptions o;
        o.sampleRate = sampleRate;
        o.pluginPolicy = offlinePluginLoadPolicy();
        if (song.loopEnabled && song.loopEndBeat > song.loopStartBeat)
        {
            o.fromBeat = song.loopStartBeat;
            o.toBeat = song.loopEndBeat;
        }
        audio.projectPlayer().capturePluginStates (song);
        const auto out = exportSong (song, target, o);
        if (out.result.failed())
            return out.result;
        const auto& r = out.report;
        setMessage ("Exported " + target.getFileName() + " (" + juce::String (r.seconds, 1) + " s, "
                    + juce::String (r.integratedLufs, 1) + " LUFS, peak " + juce::String (r.truePeakDbtp, 1) + " dBTP)");
        return core::Result::success();
    }

    // Files --------------------------------------------------------------------------
    void Studio::replaceProject (model::Project&& p, juce::var chatsForSong)
    {
        abandonPerformance();
        disengageTranslate();
        audio.projectPlayer().clearPitchTuneAudition();
        audio.projectPlayer().clearVocalRiderPreview();
        audio.projectPlayer().stop();
        clearInputHistory();   // P3-F01: clear volatile microphone history on project close/switch
        punchState = {};       // P3-F02: reset pending punch assistant review on project switch
        song = std::move (p);
        chats = chatsForSong.isArray() ? chatsForSong : juce::var();
        ++generation;
        attachToSong();
        undoStack.clear();
        takeLanesChoice.clear();   // another song: its tracks reuse the ids
        redoStack.clear();
        undoKinds.clear();
        redoKinds.clear();
        undoLabels.clear();
        redoLabels.clear();
        patternSel = instrumentSel = trackSel = clipSel = model::invalidId;
        validateSelection();
        audio.projectPlayer().forgetRuntimes();   // a new song loads its plugins with their own settings
        applyPluginLoadPolicy();
        pushToEngine();
        audio.projectPlayer().capturePluginStates (song);   // baseline, so opening never counts as a change
        audio.projectPlayer().setPlayheadBeat (0.0);
        dirty = false;
        clearAutosave();
        listeners.call ([] (Listener& l) { l.projectChanged(); });
        listeners.call ([] (Listener& l) { l.selectionChanged(); });
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::newSong (bool demo, const model::SongInfo& info)
    {
        currentFile = juce::File();
        if (demo)
        {
            auto p = model::Project::createDemo();
            p.info = model::sanitised (info);
            p.roleRules = newSongRules();
            replaceProject (std::move (p));
            return;
        }

        // An empty song is empty (Daniel's Mac test, 11 Dec, ADR-0062): the master channel and
        // nothing else. No rack instruments, patterns, tracks, extra channels or routing; the
        // "+ Track" menu adds audio or instrument tracks as the song needs them.
        model::Project p;
        p.info = model::sanitised (info);
        p.roleRules = newSongRules();   // ADR-0215; a song that exists keeps its own rules
        replaceProject (std::move (p));
    }

    void Studio::setSongInfo (const model::SongInfo& info)
    {
        const auto clean = model::sanitised (info);
        if (clean == song.info)
            return;
        checkpoint();
        song.info = clean;
        changed();
    }

    bool Studio::setSongInfoAndTempo (const model::SongInfo& info, double startingBpm)
    {
        const auto clean = model::sanitised (info);
        const bool tempoValid = std::isfinite (startingBpm);
        const auto newBpm = tempoValid ? std::clamp (startingBpm, 20.0, 999.0) : song.bpm;
        const bool tempoChanges = tempoValid && std::abs (newBpm - song.bpm) > 1.0e-9;
        if (clean == song.info && ! tempoChanges)
            return false;
        checkpoint();
        song.info = clean;
        if (tempoChanges)
            song.setTempo (newBpm);
        changed();
        return true;
    }

    bool Studio::setSongInfoTempoAndSheet (const model::SongInfo& info, double startingBpm, const std::string& sheetText)
    {
        const auto clean = model::sanitised (info);
        const bool tempoValid = std::isfinite (startingBpm);
        const auto newBpm = tempoValid ? std::clamp (startingBpm, 20.0, 999.0) : song.bpm;
        const bool tempoChanges = tempoValid && std::abs (newBpm - song.bpm) > 1.0e-9;
        const bool sheetChanges = ! song.lyricsSheet.locked && model::lyrics::cleanSheet (sheetText) != song.lyricsSheet.text;
        if (clean == song.info && ! tempoChanges && ! sheetChanges)
            return false;
        checkpoint();
        song.info = clean;
        if (tempoChanges)
            song.setTempo (newBpm);
        if (sheetChanges)
            (void) model::lyrics::setSheetText (song, sheetText);
        changed();
        return true;
    }

    bool Studio::setLyricsSheetText (const std::string& text)
    {
        if (song.lyricsSheet.locked || model::lyrics::cleanSheet (text) == song.lyricsSheet.text)
            return false;
        checkpoint();
        (void) model::lyrics::setSheetText (song, text);
        changed();
        return true;
    }

    bool Studio::setLyricsSheetLocked (bool locked, const std::string* textBeforeLock)
    {
        const bool textChanges = locked && textBeforeLock != nullptr && ! song.lyricsSheet.locked
                              && model::lyrics::cleanSheet (*textBeforeLock) != song.lyricsSheet.text;
        if (song.lyricsSheet.locked == locked && ! textChanges)
            return false;
        checkpoint();
        if (textChanges)
            (void) model::lyrics::setSheetText (song, *textBeforeLock);
        (void) model::lyrics::setSheetLocked (song, locked);
        changed();
        return true;
    }

    int Studio::placeLyricsSheet (const model::lyrics::PlacementPlan& plan)
    {
        if (plan.lines.empty())
            return 0;
        checkpoint();
        const auto placed = model::lyrics::applyPlacement (song, plan);
        song.lyricsLaneShown = true;
        changed();
        return placed;
    }

    std::optional<model::scale::SongKey> Studio::songKey() const
    {
        return model::scale::songKeyOf (song);
    }

    void Studio::setSongKey (std::optional<model::scale::SongKey> k)
    {
        const auto text = k ? model::scale::songKeyText (*k) : std::string();
        if (song.info[model::SongField::key] == text)
            return;
        checkpoint();
        song.info[model::SongField::key] = text;
        changed();
    }

    int Studio::moveSongToKey (model::scale::SongKey to)
    {
        const auto from = songKey();
        if (! from)
        {
            setSongKey (to);
            return 0;
        }
        if (*from == to)
            return 0;
        checkpoint();
        const auto moved = model::scale::moveSongToKey (song, *from, to);
        changed();
        return moved;
    }

    core::Result Studio::saveTo (const juce::File& f)
    {
        const auto target = f.withFileExtension (songFileExtension);
        syncPluginStates();
        auto result = saveProject (song, target, songExtras());
        if (result.ok())
        {
            currentFile = target;
            dirty = false;
            clearAutosave();
            setMessage ("Saved " + target.getFileName());
            listeners.call ([] (Listener& l) { l.projectChanged(); });
        }
        return result;
    }

    core::Result Studio::openFrom (const juce::File& f, bool safeWithoutThirdParty)
    {
        if (f.hasFileExtension (zippedProjectExtension))
            return openZipped (f);   // FL's zipped projects (ADR-0075): unpack next to the zip, then open
        model::Project p;
        juce::var extras;
        auto result = loadProject (f, p, &extras);
        if (result.ok())
        {
            currentFile = f;
            safeModeThirdParty = safeWithoutThirdParty;
            applyPluginLoadPolicy();
            replaceProject (std::move (p), extras["assistantChats"]);
            setMessage (safeWithoutThirdParty
                            ? "Opened " + f.getFileName() + " without third-party plugins (Safe Recovery Mode)."
                            : "Opened " + f.getFileName());
            const auto problems = audio.projectPlayer().problems();
            if (! problems.empty() && ! safeWithoutThirdParty)
                setMessage (juce::String (static_cast<int> (problems.size())) + " item(s) could not be loaded: "
                            + juce::String::fromUTF8 (problems.front().c_str()));
            else if (const auto retired = retiredEffectSlots(); ! retired.isEmpty())
                setMessage (juce::String (retired.size()) + " legacy built-in effect slot(s) inactive (dry pass-through; audio may differ): "
                            + retired[0]);
            listeners.call ([] (Listener& l) { l.pluginsChanged(); });
        }
        return result;
    }

    juce::var Studio::songExtras() const
    {
        auto* o = new juce::DynamicObject();
        if (chats.isArray() && chats.size() > 0)
            o->setProperty ("assistantChats", chats);
        return juce::var (o);
    }

    void Studio::setAssistantChats (const juce::var& chatsToKeep)
    {
        chats = chatsToKeep;
        dirty = true;
        ++editCount;   // so the next autosave writes them
        listeners.call ([] (Listener& l) { l.projectChanged(); });
    }

    juce::String Studio::songTitle() const
    {
        if (const auto& title = song.info[model::SongField::title]; ! title.empty())
            return juce::String::fromUTF8 (title.c_str());
        return currentFile == juce::File() ? juce::String ("Untitled song") : currentFile.getFileNameWithoutExtension();
    }

    juce::String Studio::statusText() const
    {
        const auto s = audio.deviceStatus();
        if (! s.isOpen)
            return "No audio device" + (deviceError.isNotEmpty() ? ": " + deviceError : juce::String());
        return juce::String (s.deviceName) + "  |  " + juce::String (s.sampleRate / 1000.0, 1) + " kHz  |  "
             + juce::String (s.bufferSizeSamples) + " samples  |  "
             + juce::String (s.bufferSizeSamples * 1000.0 / std::max (1.0, s.sampleRate), 1) + " ms";
    }

    void Studio::setMessage (const juce::String& m)
    {
        message = m;
        if (m.isNotEmpty())
            applog::write (m);
        listeners.call ([] (Listener& l) { l.transportChanged(); });
    }

    void Studio::timerCallback()
    {
        if (keyWarning.isNotEmpty())
            setMessage (std::exchange (keyWarning, {}));
        audio.projectPlayer().collectGarbage();
        audio.engineProcessor().collectTranslateGarbage();
        if (audio.projectPlayer().latencyChanged())
            pushToEngine();   // a plugin or Oversample/Linear phase changed its latency: redo delay compensation
        if (audio.projectPlayer().sampleRateInUse() != loggerRate)
            applyAudioLogger();
        pollInputHistory();
        pollLooper();
        pollAutomation();
        pollSampleScan();
        pollSimilarSearch();
        drainScoreLog();
        // Only while something is held elsewhere: new devices announce themselves.
        if (watchingMidi && ! midiWatch.busyNames().isEmpty()
            && juce::Time::getMillisecondCounter() - lastMidiCheck >= midiCheckMs)
            checkMidiInputs();
        (void) liftTypedKeys();
        if (isRecording())
        {
            drainRecordedMidi();   // keeps the capture FIFO from filling on long takes
            updateLivePreview();
        }

        pollLaunch();
        stopAtSongEnd();

        if (recovery != nullptr && ! isRecording()
            && juce::Time::getMillisecondCounter() - lastAutosaveCheck >= static_cast<juce::uint32> (autosaveIntervalMs))
            autosaveNow();

        const auto playing = isPlaying();
        if (playing != lastPlaying)
        {
            lastPlaying = playing;
            listeners.call ([] (Listener& l) { l.transportChanged(); });
        }
    }
}

// -------------------------------------------------------------------------------------
// Looper (ADR-0023)
namespace ms::app
{
    namespace
    {
        bool validPad (int pad) noexcept { return pad >= 0 && pad < model::Looper::numPads; }
        juce::String padLabel (int pad) { return "Pad " + juce::String (pad + 1); }
    }

    model::Id Studio::splitIntoHands (model::Id instrumentId)
    {
        const auto* inst = song.findInstrument (instrumentId);
        if (inst == nullptr)
            return model::invalidId;
        const auto name = juce::String::fromUTF8 (inst->name.c_str());
        auto before = song;
        const auto left = model::analysis::splitIntoHands (song, instrumentId);
        if (left == model::invalidId)
        {
            setMessage (name + " has no notes for a left hand to take.");
            return left;
        }
        checkpointFrom (std::move (before));
        selectInstrument (left);
        setMessage (name + " split: the left hand now plays on " + name + " left hand.");
        return left;
    }

    void Studio::looperPress (int pad)
    {
        if (! validPad (pad))
            return;
        auto& player = audio.projectPlayer();
        using Phase = engine::ProjectPlayer::LoopRecordPhase;
        const auto phase = player.looperRecordPhase();
        if (player.looperRecordPad() == pad && (phase == Phase::armed || phase == Phase::recording))
        {
            if (phase == Phase::recording && player.looperRecordIsOpen())
            {
                player.looperCloseRecording();   // a free-length loop ends here (or on the next bar)
                setMessage (padLabel (pad) + (looperFreeTake ? ": loop closed." : ": loop closes on the next bar."));
                return;
            }
            looperCancelRecording();
            return;
        }

        const auto& slot = song.looper.pads[static_cast<size_t> (pad)];
        if (slot.empty())
        {
            looperRecord (pad);
            return;
        }

        const auto state = player.looperPadState (pad);
        using State = engine::ProjectPlayer::PadState;
        if (state == State::playing || state == State::queuedPlay)
        {
            player.looperStop (pad);
            return;
        }
        player.looperLaunch (pad);
        if (! player.isPlaying())
        {
            player.play();
            listeners.call ([] (Listener& l) { l.transportChanged(); });
        }
    }

    void Studio::looperRecord (int pad)
    {
        if (! validPad (pad))
            return;
        auto& player = audio.projectPlayer();
        const auto status = audio.deviceStatus();
        if (! status.isOpen || status.activeInputChannels <= 0)
        {
            setMessage ("The looper records from the audio input: turn on an input in Settings first.");
            return;
        }
        if (player.looperRecordPhase() != engine::ProjectPlayer::LoopRecordPhase::none)
        {
            setMessage ("The looper is already recording. Press the recording pad to cancel it.");
            return;
        }
        // A free first loop starts at once and sets the tempo; otherwise a loop starts on a
        // bar (after the count-in when the transport was stopped), fixed or until pressed again.
        const bool free = song.looper.firstLoopSetsTempo && song.looper.allEmpty();
        const bool open = free || song.looper.recordBars <= 0;
        const auto beats = open ? 0.0 : song.looper.recordBars * song.beatsPerBar();
        engine::ProjectPlayer::LoopRecordStart start;
        start.atOnce = free;
        start.countInBeats = ! free && ! player.isPlaying() ? model::countInBeats (countInSetting, song.beatsPerBar()) : 0.0;
        const auto latency = static_cast<int> (std::lround (std::max (0.0, recordLatencySeconds()) * std::max (1.0, status.sampleRate)));
        if (! player.looperRecord (pad, beats, latency, start))
        {
            setMessage ("The looper could not start recording.");
            return;
        }
        looperFreeTake = free;
        player.looperStop (pad);
        if (! player.isPlaying())
        {
            player.play();
            listeners.call ([] (Listener& l) { l.transportChanged(); });
        }
        if (free)
            setMessage (padLabel (pad) + ": recording. Press the pad again to close the loop; its length sets the tempo.");
        else if (open)
            setMessage (padLabel (pad) + ": recording from the next bar. Press the pad again to close it on a bar.");
        else
            setMessage (padLabel (pad) + ": recording " + juce::String (song.looper.recordBars)
                        + (song.looper.recordBars == 1 ? " bar" : " bars")
                        + (start.countInBeats > 0.0 ? " after the count-in." : " from the next bar."));
    }

    void Studio::looperOverdub (int pad)
    {
        if (! validPad (pad))
            return;
        const auto& slot = song.looper.pads[static_cast<size_t> (pad)];
        if (slot.empty())
        {
            looperRecord (pad);
            return;
        }
        auto& player = audio.projectPlayer();
        const auto status = audio.deviceStatus();
        if (! status.isOpen || status.activeInputChannels <= 0)
        {
            setMessage ("The looper records from the audio input: turn on an input in Settings first.");
            return;
        }
        if (player.looperRecordPhase() != engine::ProjectPlayer::LoopRecordPhase::none)
        {
            setMessage ("The looper is already recording. Press the recording pad to cancel it.");
            return;
        }
        const auto base = player.loadAudio (slot.audioFile);
        const auto latency = static_cast<int> (std::lround (std::max (0.0, recordLatencySeconds()) * std::max (1.0, status.sampleRate)));
        looperFreeTake = false;
        if (base == nullptr || ! player.looperRecord (pad, slot.lengthBeats, latency, base))
        {
            setMessage ("The looper could not start the overdub.");
            return;
        }
        player.looperLaunch (pad);
        if (! player.isPlaying())
        {
            player.play();
            listeners.call ([] (Listener& l) { l.transportChanged(); });
        }
        setMessage (padLabel (pad) + ": overdub from the loop start.");
    }

    void Studio::looperCancelRecording()
    {
        audio.projectPlayer().looperCancelRecording();
    }

    void Studio::looperStopAll()
    {
        auto& player = audio.projectPlayer();
        player.looperStopAll();
        player.looperCancelRecording();
    }

    core::Result Studio::looperLoadFile (int pad, const juce::File& file)
    {
        if (! validPad (pad))
            return core::Result::failure ("No such pad.");
        juce::AudioBuffer<float> buffer;
        double rate = 0.0;
        if (const auto r = readAudioFile (file, buffer, rate); r.failed())
            return r;
        if (buffer.getNumSamples() < 2 || rate <= 0.0)
            return core::Result::failure ("The file holds no audio.");

        const auto seconds = buffer.getNumSamples() / rate;
        const auto barBeats = song.beatsPerBar();
        const auto bars = std::clamp (std::round (seconds * song.bpm / 60.0 / barBeats), 1.0, 64.0);

        checkpoint();
        auto& slot = song.looper.pads[static_cast<size_t> (pad)];
        slot.audioFile = file.getFullPathName().toStdString();
        slot.lengthBeats = bars * barBeats;
        slot.name = file.getFileNameWithoutExtension().toStdString();
        changed();
        setMessage (padLabel (pad) + ": " + file.getFileName() + " as " + juce::String (static_cast<int> (bars))
                    + (bars == 1.0 ? " bar." : " bars."));
        return core::Result::success();
    }

    void Studio::looperClear (int pad)
    {
        if (! validPad (pad))
            return;
        auto& player = audio.projectPlayer();
        if (player.looperRecordPad() == pad)
            player.looperCancelRecording();
        player.looperStop (pad);
        checkpoint();
        song.looper.pads[static_cast<size_t> (pad)] = model::LooperPad {};
        changed();
    }

    void Studio::looperSetGain (int pad, float gain)
    {
        if (! validPad (pad))
            return;
        checkpoint();
        song.looper.pads[static_cast<size_t> (pad)].gain = std::clamp (gain, 0.0f, 2.0f);
        changed();
    }

    void Studio::looperSetChannel (int pad, int channel)
    {
        if (! validPad (pad) || channel < 0 || channel >= static_cast<int> (song.mixer.size()))
            return;
        checkpoint();
        song.looper.pads[static_cast<size_t> (pad)].mixerChannel = channel;
        changed();
    }

    void Studio::looperRename (int pad, const std::string& name)
    {
        if (! validPad (pad))
            return;
        checkpoint();
        song.looper.pads[static_cast<size_t> (pad)].name = name;
        changed();
    }

    void Studio::looperSetRecordBars (int bars)
    {
        checkpoint();
        song.looper.recordBars = std::clamp (bars, 1, model::Looper::maxRecordBars);
        changed();
    }

    void Studio::looperSetQuantize (model::LaunchQuantize q)
    {
        checkpoint();
        song.looper.quantize = q;
        changed();
    }

    model::Id Studio::looperToArrangement (int pad)
    {
        if (! validPad (pad))
            return model::invalidId;
        const auto slot = song.looper.pads[static_cast<size_t> (pad)];
        if (slot.empty())
        {
            setMessage ("That pad is empty.");
            return model::invalidId;
        }
        const auto file = fittedPadFile (pad, slot);
        if (file.empty())
            return model::invalidId;

        const auto from = song.loopEnabled && song.loopEndBeat > song.loopStartBeat ? song.loopStartBeat : 0.0;
        const auto to = song.loopEnabled && song.loopEndBeat > song.loopStartBeat ? song.loopEndBeat : 4.0 * slot.lengthBeats;

        checkpoint();
        const auto name = slot.name.empty() ? padLabel (pad).toStdString() : slot.name;
        const auto trackId = song.addTrack (name);
        if (auto* track = song.findTrack (trackId))
            track->mixerChannel = slot.mixerChannel;
        int clips = 0;
        for (double at = from; at < to - 1.0e-6 && clips < 512; at += slot.lengthBeats, ++clips)
        {
            const auto id = song.addAudioClip (trackId, file, at, std::min (slot.lengthBeats, to - at));
            if (auto* clip = song.findClip (id))
                clip->gain = slot.gain;
        }
        selectTrack (trackId);
        changed();
        setMessage (juce::String::fromUTF8 (name.c_str()) + ": " + juce::String (clips) + " copies on a new track.");
        return trackId;
    }

    std::string Studio::fittedPadFile (int pad, const model::LooperPad& slot)
    {
        juce::AudioBuffer<float> buffer;
        double rate = 0.0;
        if (const auto r = readAudioFile (juce::File (juce::String::fromUTF8 (slot.audioFile.c_str())), buffer, rate);
            r.failed() || buffer.getNumSamples() < 2)
        {
            setMessage ("Cannot read the pad's audio.");
            return {};
        }

        // Arrangement clips play at the file's own speed, so fit the loop to the song tempo first.
        const auto wanted = static_cast<int> (std::llround (slot.lengthBeats * 60.0 / song.bpm * rate));
        if (std::abs (wanted - buffer.getNumSamples()) <= static_cast<int> (rate * 0.0005))
            return slot.audioFile;
        const auto fitted = resampled (buffer, static_cast<double> (buffer.getNumSamples()), static_cast<double> (wanted));
        const auto out = looperFolder().getNonexistentChildFile (padLabel (pad) + " fitted", ".wav");
        if (const auto r = writeFloatWav (out, fitted, rate); r.failed())
        {
            setMessage ("Cannot write the fitted loop: " + juce::String::fromUTF8 (r.message().c_str()));
            return {};
        }
        return out.getFullPathName().toStdString();
    }

    void Studio::looperSetGroup (int pad, int group)
    {
        if (! validPad (pad))
            return;
        checkpoint();
        song.looper.pads[static_cast<size_t> (pad)].group = std::clamp (group, 0, model::LooperPad::numGroups);
        changed();
    }

    void Studio::looperSetOneShot (int pad, bool on)
    {
        if (! validPad (pad))
            return;
        checkpoint();
        song.looper.pads[static_cast<size_t> (pad)].oneShot = on;
        changed();
    }

    bool Studio::looperUndoLayer (int pad)
    {
        if (! validPad (pad) || song.looper.pads[static_cast<size_t> (pad)].undoLayers.empty())
            return false;
        checkpoint();
        model::looper::undoLayer (song.looper.pads[static_cast<size_t> (pad)]);
        changed();
        setMessage (padLabel (pad) + ": layer undone.");
        return true;
    }

    bool Studio::looperRedoLayer (int pad)
    {
        if (! validPad (pad) || song.looper.pads[static_cast<size_t> (pad)].redoLayers.empty())
            return false;
        checkpoint();
        model::looper::redoLayer (song.looper.pads[static_cast<size_t> (pad)]);
        changed();
        setMessage (padLabel (pad) + ": layer redone.");
        return true;
    }

    void Studio::looperSetBankSize (int pads)
    {
        checkpoint();
        song.looper.bankSize = pads == 8 ? 8 : 16;
        changed();
    }

    void Studio::looperSetHearInput (bool on)
    {
        checkpoint();
        song.looper.hearInput = on;
        changed();
        setMessage (on ? "Hear Input on: the audio input plays to the master." : "Hear Input off.");
    }

    void Studio::looperSetCapturePerformance (bool on)
    {
        checkpoint();
        song.looper.capturePerformance = on;
        changed();
    }

    void Studio::looperSetFirstLoopSetsTempo (bool on)
    {
        checkpoint();
        song.looper.firstLoopSetsTempo = on;
        changed();
    }

    void Studio::commitLooperPerformance()
    {
        const auto endBeat = audio.projectPlayer().looperClockBeat();
        auto events = std::move (perfEvents);
        auto files = std::move (perfFiles);
        perfEvents.clear();
        perfFiles.clear();
        if (! song.looper.capturePerformance || events.empty())
            return;
        const auto windows = model::looper::windows (events, files, endBeat, perfInitialFiles);
        if (windows.empty())
            return;

        checkpoint();   // the whole performance is one undo step
        std::map<int, model::Id> trackFor;
        std::map<std::string, std::string> fitted;
        int clips = 0;
        for (const auto& w : windows)
        {
            if (! validPad (w.pad))
                continue;
            auto slot = song.looper.pads[static_cast<size_t> (w.pad)];
            if (slot.lengthBeats <= 0.0)
                continue;
            slot.audioFile = w.file;
            auto& file = fitted[w.file];
            if (file.empty())
                file = fittedPadFile (w.pad, slot);
            if (file.empty())
                continue;

            auto& trackId = trackFor[w.pad];
            if (trackId == model::invalidId)
            {
                trackId = song.addTrack (slot.name.empty() ? padLabel (w.pad).toStdString() : slot.name);
                if (auto* track = song.findTrack (trackId))
                    track->mixerChannel = slot.mixerChannel;
            }
            const auto id = song.addAudioClip (trackId, file, w.fromBeat, w.toBeat - w.fromBeat);
            if (auto* clip = song.findClip (id))
            {
                clip->loop = true;
                clip->gain = slot.gain;
                const auto phase = std::fmod (std::max (0.0, w.fromBeat - w.anchorBeat), slot.lengthBeats);
                clip->audioOffsetSeconds = phase * 60.0 / song.bpm;
                ++clips;
            }
        }
        changed();
        setMessage ("Looper performance captured: " + juce::String (static_cast<int> (trackFor.size()))
                    + (trackFor.size() == 1 ? " track, " : " tracks, ") + juce::String (clips)
                    + (clips == 1 ? " clip. Undo removes it." : " clips. Undo removes them."));
    }

    void Studio::pollLooper()
    {
        auto& player = audio.projectPlayer();

        // Performance capture: what the pads play from transport start to stop.
        const bool playing = player.isPlaying();
        std::vector<engine::ProjectPlayer::LooperEvent> events;
        player.takeLooperEvents (events);
        if (playing && ! perfRunning)
        {
            perfRunning = true;
            perfEvents.clear();
            perfFiles.clear();
            perfInitialFiles.clear();
            for (const auto& pad : song.looper.pads)
                perfInitialFiles.push_back (pad.audioFile);
        }
        if (perfRunning)
            for (const auto& e : events)
                perfEvents.push_back ({ e.pad, e.started, e.beat, e.anchorBeat });
        if (! playing && perfRunning)
        {
            perfRunning = false;
            commitLooperPerformance();
        }

        using Phase = engine::ProjectPlayer::LoopRecordPhase;
        const auto phase = player.looperRecordPhase();
        if (phase == Phase::cancelled)
        {
            player.looperReleaseRecording();
            setMessage ("Looper recording cancelled.");
            return;
        }
        if (phase != Phase::done)
            return;

        int pad = 0;
        double beats = 0.0, rate = 0.0;
        juce::AudioBuffer<float> loop;
        const bool overdub = player.looperRecordIsOverdub();
        if (! player.copyFinishedLoop (pad, beats, loop, rate))
            return;

        const auto file = looperFolder().getNonexistentChildFile (padLabel (pad) + " "
                                                                  + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S"), ".wav");
        if (const auto r = writeFloatWav (file, loop, rate); r.failed())
        {
            player.looperReleaseRecording();
            setMessage ("Cannot save the loop: " + juce::String::fromUTF8 (r.message().c_str()));
            return;
        }

        const auto startBeat = player.looperRecordStartBeat();
        const auto path = file.getFullPathName().toStdString();
        checkpoint();   // one undo step per take
        auto& slot = song.looper.pads[static_cast<size_t> (pad)];
        if (overdub)
            model::looper::pushLayer (slot, path);   // Undo Layer goes back to the audio before it
        else
        {
            slot.audioFile = path;
            slot.undoLayers.clear();
            slot.redoLayers.clear();
        }
        slot.lengthBeats = beats;
        if (slot.name.empty())
            slot.name = padLabel (pad).toStdString();

        juce::String note = overdub ? ": overdub added." : ": loop recorded.";
        if (looperFreeTake && ! overdub && rate > 0.0)
        {
            // The first loop sets the tempo: count it in the fewest whole bars at 80 BPM or more.
            const auto guess = model::looper::inferTempo (loop.getNumSamples() / rate, song.beatsPerBar());
            song.bpm = std::clamp (guess.bpm, 20.0, 999.0);
            slot.lengthBeats = guess.bars * song.beatsPerBar();
            player.looperKeepTimeOnTempoChange();
            perfEvents.clear();   // the clock is re-timed: the capture starts again from here
            perfFiles.clear();
            if (static_cast<size_t> (pad) < perfInitialFiles.size())
                perfInitialFiles[static_cast<size_t> (pad)] = path;
            note = ": loop recorded, tempo set to " + juce::String (song.bpm, 1) + " BPM (" + juce::String (guess.bars)
                 + (guess.bars == 1 ? " bar)." : " bars).");
        }
        else if (perfRunning)
            perfFiles.push_back ({ pad, startBeat, path });
        looperFreeTake = false;
        changed();                       // publishes the song with the new file...
        player.looperReleaseRecording(); // ...then playback moves over to it without a gap
        setMessage (padLabel (pad) + note);
    }
}
