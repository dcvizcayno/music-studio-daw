#pragma once

#include "AudioEdit.h"
#include "BrowserLibrary.h"
#include "ChordLibrary.h"
#include "KeyMap.h"
#include "MidiImport.h"
#include "ProjectPackages.h"
#include "SessionRecovery.h"
#include "SetupSettings.h"
#include "SampleLibraryFile.h"
#include "SignalChainFile.h"
#include "TranslatePreferences.h"

#include <ms/engine/MidiInputWatch.h>
#include <ms/engine/JuceAudioEngine.h>
#include <ms/engine/PluginCatalog.h>
#include <ms/engine/PluginLoadMarker.h>
#include <ms/engine/PluginPolicy.h>
#include <ms/engine/PluginRemoval.h>
#include <ms/model/RecordOver.h>
#include <ms/model/Lyrics.h>
#include <ms/model/Project.h>
#include <ms/model/Recording.h>
#include <ms/model/Scales.h>
#include <ms/model/Looper.h>
#include <ms/model/Launch.h>
#include <ms/model/AutomationWriter.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <deque>
#include <map>
#include <optional>
#include <set>

namespace ms::app
{
    /** The app's single source of truth: the song, the engine, selection, transport,
        undo history and the current file. Views read from it and edit through it.

        Editing rule for views: call checkpoint() once at the start of a gesture
        (mouse down, menu command), mutate project(), then call changed(). Every
        change is pushed to the engine as a new snapshot immediately. */
    class Studio final : private juce::Timer
    {
    public:
        struct Listener
        {
            virtual ~Listener() = default;
            virtual void projectChanged() {}
            virtual void routingLayoutChanged() {} ///< visual-only routing layout or live send-level update (no engine snapshot rebuild)
            virtual void selectionChanged() {}
            virtual void transportChanged() {}
            virtual void pluginsChanged() {}   ///< the plugin catalog, policy or scan progress changed
            virtual void beforePluginsUnload() {} ///< called right before blocked/safe-mode runtimes are dropped so open editors close first
            virtual void libraryChanged() {}   ///< starred items, tags or saved presets changed (ADR-0066)
            virtual void chordIdeasChanged() {} ///< saved progressions or the count of your songs changed (ADR-0073)
        };

        Studio();
        ~Studio() override;

        [[nodiscard]] model::Project& project() noexcept { return song; }
        [[nodiscard]] engine::JuceAudioEngine& engine() noexcept { return audio; }
        [[nodiscard]] engine::ProjectPlayer& player() noexcept { return audio.projectPlayer(); }

        // Editing
        void checkpoint();
        /** Pushes a snapshot taken earlier (for edits that only checkpoint once they succeed). */
        void checkpointFrom (model::Project before);
        /** Where the next undo step goes. Kept from before a long edit, it lets checkpointAt put that
            edit's step below steps added meanwhile (ADR-0230). */
        [[nodiscard]] size_t undoPosition() const noexcept { return undoDropped + undoStack.size(); }
        void checkpointAt (model::Project before, size_t position);
        /** Commits a visual-only routing layout edit into the chronological undo history without
            rebuilding the audio playback snapshot or refitting tempo clips. */
        void commitRoutingLayout (model::Project before, const std::string& label = {});
        /** Updates non-undoable routing view preferences / camera state without touching audio. */
        void updateRoutingViewState (const model::RoutingViewState& view);
        /** Live send-level update for continuous drag/wheel gestures: uses the lock-free engine
            gain table when the send is already active in the snapshot (0 setProject() rebuilds),
            falling back to a single snapshot push only when activating an inactive/static-zero send. */
        void setLiveSendLevel (int fromChannel, int toChannel, float level);
        /** Non-destructive channel peak read safe for concurrent Mixer, Routing, and FloatingStrip meters. */
        [[nodiscard]] engine::LevelReading readChannelPeak (int channel) const noexcept;
        void changed();
        bool undo();
        bool redo();
        [[nodiscard]] bool canUndo() const noexcept { return ! undoStack.empty(); }
        [[nodiscard]] bool canRedo() const noexcept { return ! redoStack.empty(); }
        [[nodiscard]] bool isDirty() const noexcept { return dirty; }
        /** Copies every plugin's current settings into the song. A plugin whose settings
            changed since the last copy marks the song as changed (not an undo step).
            Called before saving, autosaving and asking about unsaved changes. */
        bool syncPluginStates();

        // Plugins (ADR-0050, ADR-0149)
        [[nodiscard]] const engine::PluginCatalog& pluginCatalog() const noexcept { return plugins; }
        [[nodiscard]] const engine::PluginPolicy& pluginPolicy() const noexcept { return policy; }
        /** True when `e` is usable on disk AND not hidden, disabled, or quarantined. */
        [[nodiscard]] bool isPluginVisibleInPickers (const engine::PluginEntry& e) const;
        /** Immutable policy snapshot for offline export and track freeze. */
        [[nodiscard]] engine::PluginLoadPolicy offlinePluginLoadPolicy() const;

        /** Third-party plugin slots in the current song currently skipped due to disabled,
            quarantined, missing-on-disk, or Safe Recovery mode (for Export warnings & banners). */
        [[nodiscard]] juce::StringArray skippedThirdPartySlots() const;

        /** Inactive retired built-in effect slots (e.g. legacy Mr. Vocal Studio) in the current song,
            shown in load and pre-export warnings so the user knows audio may differ. */
        [[nodiscard]] juce::StringArray retiredEffectSlots() const;

        /** Safe Song Recovery mode: when true, no third-party plugins are loaded while all
            built-in "Mr " effects remain active and all pluginState bytes stay untouched. */
        [[nodiscard]] bool isSafeModeThirdParty() const noexcept { return safeModeThirdParty; }
        void setSafeModeThirdParty (bool on);

        /** Out-of-process third-party plugin sandbox isolation (P2-5, ADR-0179). */
        [[nodiscard]] bool isSandboxThirdParty() const noexcept { return policy.sandboxThirdParty; }
        void setSandboxThirdParty (bool on);

        /** Checks for an un-cleared plugin-load-active.json left by a previous host crash.
            Auto-quarantines that plugin, saves plugin-policy.json, clears the marker, and
            returns the crash details if one was found. Call once at startup. */
        [[nodiscard]] std::optional<engine::PendingPluginLoad> checkPendingCrashMarker();

        /** Policy & collection edits (saved atomically to plugin-policy.json).
            Disabling or quarantining immediately captures live plugin states, closes editors,
            and unloads blocked runtimes while preserving song slots and pluginState bytes. */
        void setPluginHidden (const juce::String& path, bool on, const juce::String& stableId = {});
        void setPluginDisabled (const juce::String& path, bool on, const juce::String& stableId = {});
        void quarantinePlugin (const juce::String& path, engine::QuarantineReason reason, const juce::String& detail,
                               const juce::String& stableId = {});
        void restoreQuarantinedPlugin (const juce::String& path, const juce::String& stableId = {});
        void addPluginCollection (const juce::String& name);
        void renamePluginCollection (const juce::String& oldName, const juce::String& newName);
        void removePluginCollection (const juce::String& name);
        void setPluginInCollection (const juce::String& path, const juce::String& collectionName, bool on, const juce::String& stableId = {});

        /** What addPluginEffect did: the new effect (invalidId when nothing was added) and
            a line for the status bar. */
        struct PluginEffectResult
        {
            model::Id effect = model::invalidId;
            juce::String message;
            bool rejectedInstrument = false;   ///< the plugin is an instrument; the song is unchanged
        };
        /** Puts a plugin effect in the next free slot of a mixer channel, as one undo step.
            Mixer slots take effects only (ADR-0063): an instrument, known from the plugin
            catalog or found when the file loads, is refused and the song is left as it was. */
        PluginEffectResult addPluginEffect (int channel, const juce::String& pluginPath);
        /** Scans the plugin folders in the background: new and changed files, or every file. */
        void scanPlugins (bool everything = false);
        /** Scans one specific plugin folder without pruning entries from other folders. */
        void scanPluginFolder (const juce::File& folder, bool everything = false);
        /** Probes a single plugin in an isolated child process on a background thread.
            Passing restores it from quarantine; crash/timeout re-quarantines cleanly. */
        void retestPluginInIsolation (const juce::File& file);
        /** Clears only the rebuildable plugin-cache.json; keeps policy, quarantine, stars and collections. */
        void resetPluginCache();
        void stopPluginScan();
        [[nodiscard]] bool isScanningPlugins() const noexcept { return scanner != nullptr || retestRunning.load(); }
        /** "Scanning 3 of 12: Name.vst3", or empty when no scan runs. */
        [[nodiscard]] juce::String pluginScanStatus() const { return scanStatus; }
        [[nodiscard]] bool lastPluginScanTruncated() const noexcept { return scanTruncated; }
        [[nodiscard]] const std::vector<engine::ScanRootStatus>& lastPluginScanRoots() const noexcept { return lastScanRoots; }

        // Third-party plugin removal & cleanup (ADR-0149 Addendum)
        /** RAII guard that marks an offline export or freeze job active so plugin removal is blocked while rendering. */
        struct ScopedRenderJob
        {
            explicit ScopedRenderJob (std::atomic<int>* c = nullptr) noexcept : counter (c)
            {
                if (counter != nullptr) counter->fetch_add (1, std::memory_order_relaxed);
            }
            ScopedRenderJob (ScopedRenderJob&& other) noexcept : counter (other.counter) { other.counter = nullptr; }
            ScopedRenderJob& operator= (ScopedRenderJob&& other) noexcept
            {
                if (this != &other) { release(); counter = other.counter; other.counter = nullptr; }
                return *this;
            }
            ~ScopedRenderJob() { release(); }
            void release() noexcept
            {
                if (counter != nullptr) { counter->fetch_sub (1, std::memory_order_relaxed); counter = nullptr; }
            }
            ScopedRenderJob (const ScopedRenderJob&) = delete;
            ScopedRenderJob& operator= (const ScopedRenderJob&) = delete;
            std::atomic<int>* counter = nullptr;
        };
        [[nodiscard]] ScopedRenderJob beginExternalRenderJob() noexcept { return ScopedRenderJob (&activeRenderJobs); }
        [[nodiscard]] bool isRenderingOrFreezing() const noexcept { return activeRenderJobs.load (std::memory_order_relaxed) > 0; }
        /** Optional UI hook reporting whether an editor window for `normalizedPathKey` is currently open. */
        std::function<bool (const juce::String& normalizedPathKey)> isPluginEditorOpen;

        [[nodiscard]] engine::PluginRemovalBusyState pluginRemovalBusyStateFor (const juce::String& path) const;
        [[nodiscard]] engine::PluginRemovalEligibility evaluatePluginRemoval (const juce::String& path, const juce::String& stableId = {}) const;
        [[nodiscard]] engine::PluginRemovalResult performPluginRemoval (engine::PluginRemovalAction action,
                                                                        const engine::PluginRemovalEligibility& prechecked);
        [[nodiscard]] engine::UninstallReconcileReport reconcilePluginUninstall (const juce::StringArray& pathsToCheck);
        /** Retries persisting plugin-cache.json and notifies listeners without repeating any filesystem deletion. */
        bool refreshPluginCatalogPersistence();

        // Browser (ADR-0066)
        /** Starred items and tags, kept in "browser.json" beside the app settings. */
        [[nodiscard]] browser::Library& browserLibrary() noexcept { return library; }
        /** Writes the starred items and tags when they changed, and tells the listeners (also
            call it after saving a preset, so the browser lists it). */
        void saveBrowserLibrary();
        /** Where plugin presets are saved and found: <library>/Presets. */
        [[nodiscard]] juce::File presetsFolder() const { return browser::presetsFolder (userLibraryFolder()); }
        /** Plays an audio file straight to the speakers (not through the mixer), replacing any
            preview: its first `previewSeconds`, or all of it (up to 10 minutes) with `wholeFile`.
            Returns why it could not, or an empty string. */
        juce::String previewAudioFile (const juce::File&, bool wholeFile);
        void stopPreview();
        /** Plays audio already in memory (the Master tab's reference, ADR-0078) from
            `startSeconds`, at `gainDb` and without the preview's usual -3 dB, up to 10 minutes. */
        void previewBuffer (const juce::AudioBuffer<float>&, double sampleRate, double startSeconds, float gainDb);
        [[nodiscard]] bool isPreviewing() const noexcept { return audio.projectPlayer().isPreviewingAudio(); }
        static constexpr double previewSeconds = 10.0;
        /** FL's Shift+Up/Down in the browser: puts the sample on the selected instrument when it is
            a sampler, otherwise adds a sampler channel for it and selects it. `newStep` false joins
            the previous call's undo step (stepping through a folder is one undo step).
            Returns the instrument, or invalidId. */
        model::Id sendSampleToSelected (const juce::File&, bool newStep);

        // Chord ideas (ADR-0073)
        /** Chord moves counted in the songs folder, or nullptr while counting is off or has not
            finished. Counting runs on a worker thread; listeners hear chordIdeasChanged(). */
        [[nodiscard]] const model::harmony::PairCounts* yourChordMoves() const noexcept;
        /** "Counting your songs...", "From 12 of your songs", "Counting is off" and so on. */
        [[nodiscard]] juce::String chordIndexStatus() const;
        [[nodiscard]] bool countYourSongs() const;
        /** Turns counting on (and starts it) or off (the counts are dropped). Saved in app.settings. */
        void setCountYourSongs (bool);
        /** Counts again when counting is on and no count is running (new or changed songs). */
        void refreshChordIndex();
        /** Puts counts in place without reading any files (screenshots and tests). */
        void setYourChordMoves (model::harmony::PairCounts, int songs);
        /** Progressions the user saved, kept in "progressions.json" beside app.settings. */
        [[nodiscard]] const std::vector<model::harmony::Progression>& savedProgressions();
        /** Adds a progression (newest first) and writes the file; false when it could not be written. */
        bool saveProgression (model::harmony::Progression);
        bool deleteSavedProgression (std::size_t index);
        /** Keeps saved progressions in memory only (screenshot runs never touch the user's file). */
        void keepProgressionsInMemory() noexcept { progressionsInMemory = true; }

        // Folders (Setup > Files)
        [[nodiscard]] const setup::Folders& folders() const noexcept { return userFolders; }
        /** Takes effect on the next Browser rescan and plugin scan. */
        void setFolders (setup::Folders f) { userFolders = std::move (f); }
        /** The standard plugin folders plus the user's own. */
        [[nodiscard]] juce::Array<juce::File> pluginFolders() const;

        // Selection
        [[nodiscard]] model::Id selectedPattern() const noexcept { return patternSel; }
        [[nodiscard]] model::Id selectedInstrument() const noexcept { return instrumentSel; }
        [[nodiscard]] model::Id selectedTrack() const noexcept { return trackSel; }
        [[nodiscard]] model::Id selectedClip() const noexcept { return clipSel; }
        void selectPattern (model::Id);
        void selectInstrument (model::Id);
        void selectTrack (model::Id);
        void selectClip (model::Id);
        /** The chord selected on the chord lane (ADR-0070), or invalidId. */
        [[nodiscard]] model::Id selectedChord() const noexcept { return chordSel; }
        void selectChord (model::Id);

        // Clip clipboard (one clip, in this window)
        bool copyClip (model::Id clipId);
        /** Pastes on a track at a beat, as one undo step. Returns the new clip, or invalidId. */
        model::Id pasteClip (model::Id trackId, double beat);
        [[nodiscard]] bool canPaste() const noexcept { return clipboard.has_value(); }

        // Audio clip editor (every edit writes a new file in audioEditsFolder(); one undo step each)
        /** With `everyClipOfFile`, a length-keeping edit also moves the other clips that play
            the same file onto the edited copy (they keep their place). */
        core::Result editAudio (model::Id clipId, const AudioEditRequest&, bool everyClipOfFile = false);
        /** The audio editor's Normalize over whole clips, one undo step for all of them (ADR-0224).
            Each clip gets a new file of its own; other clips of the same recording stay as they are.
            Silent clips, clips in a comp and clips that are not audio are left out. */
        core::Result normalizeClips (const std::vector<model::Id>& clipIds, float peakDb);
        /** F02 · Spectral Repair (ADR-0153): non-destructive copy-on-write spectral edit with 1-step Undo. */
        core::Result applySpectralRepair (model::Id clipId, const dsp::spectralRepair::Request&,
                                          bool everyClipOfFile = false,
                                          dsp::spectralRepair::Report* reportOut = nullptr);
        /** F04 · Room Tail Reduction — Mr DeReverb (ADR-0155): reversible copy-on-write room tail edit with 1-step Undo. */
        core::Result applyDeReverb (model::Id clipId, const dsp::deReverb::Request&,
                                    bool everyClipOfFile = false,
                                    dsp::deReverb::Report* reportOut = nullptr);
        /** F05 · Mouth Click & Plosive Repair (ADR-0156): commits the entire accepted group in 1 Undo step. */
        core::Result applyMouthRepair (model::Id clipId, const dsp::mouthRepair::ApplyRequest&,
                                       bool everyClipOfFile = false,
                                       dsp::mouthRepair::ApplyReport* reportOut = nullptr);
        /** How many other audio clips play this clip's file. */
        [[nodiscard]] int otherClipsUsingFile (model::Id clipId) const;
        /** Writes the clip gain or its fades into a new file and resets them (one undo step). */
        core::Result bakeClip (model::Id clipId, BakeWhat);
        /** Sets the clip gain so the loudest peak it plays reaches `peakDb` (no new file). */
        core::Result normalizeClipGain (model::Id clipId, float peakDb);
        void setClipLoop (model::Id clipId, bool on);

        // Automation writing (ADR-0040)
        /** A control (fader, pan knob, effect knob) is grabbed or let go. Lanes in Touch or
            Latch for that control start or stop writing while the song plays. */
        void automationGesture (model::AutomationTarget, int channel, model::Id effectId, const std::string& param, bool begin, int sendTarget = -1);
        void setLaneMode (model::Id laneId, model::AutomationMode);
        /** The value a control has now under its lane (read from the curve at the playhead),
            or nothing when no enabled lane drives it or the lane is being written. */
        [[nodiscard]] std::optional<float> automatedValue (model::AutomationTarget, int channel, model::Id effectId = model::invalidId,
                                                           const std::string& param = {}, int sendTarget = -1) const;
        /** Tempo matching: the clip's file is at `sourceBpm`; it is stretched to the song tempo
            (pitch kept) and again whenever the tempo changes. 0 turns it off. */
        core::Result setClipSourceTempo (model::Id clipId, double sourceBpm);
        /** True while background polyphonic tempo refitting (P2-4, ADR-0178) is in flight. */
        [[nodiscard]] bool isTempoRefitRunning() const noexcept { return tempoRefitRunning; }
        /** Blocks until any in-flight background tempo refit completes and applies its results. */
        void waitForTempoRefit();
        /** What an imported audio clip does with its detected tempo (ADR-0089): fit plays it at
            the song tempo (tempo match, pitch kept), adopt sets the song tempo to the clip's,
            leave changes nothing. */
        enum class ImportTempo { fit, adopt, leave };
        core::Result applyImportTempo (model::Id clipId, double clipBpm, ImportTempo);
        /** Called after the user imports an audio file as a clip (browser, drop, Import audio), so
            the app can detect its tempo and ask what to do (ADR-0089). */
        std::function<void (model::Id clip, std::shared_ptr<const engine::AudioAsset>)> onAudioImported;
        /** Also loads the signal chain on the clip's new channel and sets its clip gain to the
            chain's level (ADR-0093), when chains load automatically. */
        void audioImported (model::Id clipId, std::shared_ptr<const engine::AudioAsset> asset);
        /** Copies a range (seconds of the clip's file) to the audio clipboard. */
        core::Result copyAudio (model::Id clipId, double fromSeconds, double toSeconds);
        /** Copy, then delete the range. */
        core::Result cutAudio (model::Id clipId, double fromSeconds, double toSeconds);
        /** Inserts the audio clipboard at a point (seconds of the clip's file). */
        core::Result pasteAudio (model::Id clipId, double atSeconds);
        [[nodiscard]] bool canPasteAudio() const noexcept { return audioBoard.audio.getNumSamples() > 0; }
        [[nodiscard]] double audioClipboardSeconds() const noexcept
        {
            return audioBoard.sampleRate > 0.0 ? audioBoard.audio.getNumSamples() / audioBoard.sampleRate : 0.0;
        }
        [[nodiscard]] juce::File audioEditsFolder() const { return recordingsFolder().getChildFile ("Edits"); }
        [[nodiscard]] juce::File pitchTuneEditsFolder() const { return audioEditsFolder().getChildFile ("PitchTune"); }
        [[nodiscard]] static juce::File pitchAnalysisCacheFolder();

        // Mr Vocal PitchTune Note Editor & Hybrid Audition (ADR-0150, Stage B)
        /** Opens the expandable Note Editor window for `clipId` (optional `preferredLiveEffectId`). */
        std::function<void (model::Id clipId, model::Id preferredLiveEffectId)> onOpenVocalPitchEditor;
        /** Opens the F03 Harmony Builder companion window for `clipId` (ADR-0154). */
        std::function<void (model::Id clipId)> onOpenVocalHarmonyBuilder;
        /** Commits a rendered Vocal PitchTune edit to `clipId` as one undo step. Validates clip,
            source file identity, and monotonic `expectedRevision` to reject stale background renders. */
        core::Result applyPitchTuneEdit (model::Id clipId, model::PitchTuneEdit edit,
                                         const juce::File& renderedWav, std::uint64_t expectedRevision);
        /** Reverts `clipId` back to its immutable original `sourceFile` as one undo step. */
        core::Result revertClipPitchTune (model::Id clipId);
        /** Replaces a comp piece with a standalone audio clip copy of its take slice (one undo step)
            so Note Editor can edit it without mutating the take group's raw take. */
        model::Id detachCompClipForPitchTune (model::Id clipId);
        /** Transient hybrid audition override (Original / Edited / Edited + Live). Never marks the
            song dirty, never creates an undo step, and never alters offline export. */
        void setPitchTuneAudition (engine::ProjectPlayer::PitchTuneAudition audition);
        void clearPitchTuneAudition();
        [[nodiscard]] engine::ProjectPlayer::PitchTuneAudition pitchTuneAudition() const;
        /** Transient non-destructive preview override for F01 Mr Vocal Rider (ADR-0152). */
        void setVocalRiderPreview (engine::ProjectPlayer::VocalRiderPreview preview);
        void clearVocalRiderPreview();
        [[nodiscard]] engine::ProjectPlayer::VocalRiderPreview vocalRiderPreview() const;
        [[nodiscard]] ScopedRenderJob beginPitchTuneRenderJob() noexcept { return ScopedRenderJob (&activePitchTuneRenders); }
        [[nodiscard]] bool isPitchTuneRendering() const noexcept { return activePitchTuneRenders.load (std::memory_order_relaxed) > 0; }
        /** Stage C4: Converts analyzed/edited PitchTune notes on `clipId` into a tempo-map-aligned
            MIDI pattern & track (one undo step). Returns the new pattern id, or invalidId. */
        model::Id exportPitchTuneToMidiPattern (model::Id clipId, const std::vector<model::PitchTuneNote>& notes,
                                                bool includePitchBend = false);
        /** Stage C4: Writes analyzed/edited PitchTune notes on `clipId` to a Standard MIDI File (.mid). */
        core::Result exportPitchTuneToMidiFile (model::Id clipId, const std::vector<model::PitchTuneNote>& notes,
                                                const juce::File& targetMidi, bool includePitchBend = false);

        /** Moves an instrument's left-hand notes to a new copy of it (one undo step). */
        model::Id splitIntoHands (model::Id instrumentId);

        // Clip launcher (ADR-0086, StudioLaunch.cpp)
        /** Launches a track's slot at the next launch point (starting the transport when it is
            stopped). Its clip repeats into the arrangement until the slot is stopped, another
            slot on the track is launched or the transport stops. Pressing the playing slot again
            stops it. */
        void launchSlot (model::Id track, int slot);
        /** Launches slot `slot` on every track that has it and stops the other tracks. */
        void launchScene (int slot);
        void stopLaunchTrack (model::Id track);
        void stopAllLaunches();
        /** Fills each track's empty slots with its distinct clips (one undo step). */
        int fillLaunchSlots();
        /** Copies an arrangement clip into a slot of its track (-1 = the first empty one). */
        bool putClipInSlot (model::Id clipId, int slot = -1);
        void clearLaunchSlot (model::Id track, int slot);
        void setLaunchSync (model::LaunchQuantize);
        void setKeepPerformance (bool);
        [[nodiscard]] bool performing() const noexcept { return launchActive; }
        /** Ends the performance now, as stopping the transport does (kept or discarded). */
        void finishPerformance() { endPerformance(); }
        [[nodiscard]] const model::launch::Session& launchSession() const noexcept { return launchState; }

        // Looper (ADR-0023)
        /** The pad's button: an empty pad records a loop (starting the transport), a playing
            pad stops, any other pad starts. While a recording is armed or running on this pad,
            pressing it cancels the recording. */
        void looperPress (int pad);
        /** Layers a new pass onto a pad with audio, from its next loop start (starts it if needed). */
        void looperOverdub (int pad);
        /** Records a fresh loop into the pad, replacing what it held once the take is done. */
        void looperRecord (int pad);
        void looperCancelRecording();
        void looperStopAll();
        /** Puts an audio file on a pad; its length is rounded to whole bars at the song tempo. */
        core::Result looperLoadFile (int pad, const juce::File&);
        void looperClear (int pad);
        void looperSetGain (int pad, float gain);
        void looperSetChannel (int pad, int channel);
        void looperRename (int pad, const std::string& name);
        void looperSetRecordBars (int bars);
        void looperSetQuantize (model::LaunchQuantize);
        /** Copies the pad's loop into the arrangement: a new track with the loop repeated
            over the loop range (or four times when looping is off). Returns the track. */
        model::Id looperToArrangement (int pad);
        // Looper, ADR-0037
        void looperSetGroup (int pad, int group);          ///< 0 = none, 1..4 = A..D
        void looperSetOneShot (int pad, bool);
        /** Back to the pad's audio before its last overdub (one song undo step). */
        bool looperUndoLayer (int pad);
        bool looperRedoLayer (int pad);
        void looperSetBankSize (int pads);                 ///< 8 or 16
        void looperSetHearInput (bool);
        void looperSetCapturePerformance (bool);
        void looperSetFirstLoopSetsTempo (bool);
        /** Peak of the audio input since the last call (the looper's meter). */
        [[nodiscard]] float looperInputLevel() { return audio.projectPlayer().takeLooperInputLevel(); }
        /** Writes what the pads played since the transport started onto new tracks, one per
            pad, as looping clips over the times each pad sounded. One undo step. Called on stop. */
        void commitLooperPerformance();
        [[nodiscard]] juce::File looperFolder() const { return recordingsFolder().getChildFile ("Looper"); }

        // MIDI files
        /** Imports a MIDI file as new tracks at `atBeat` (one undo step). `options` choose each
            part's sound, the target track and splitting; generalMidi is filled in here. */
        core::Result importMidi (const juce::File&, double atBeat, MidiImportOptions options = {});
        /** Shared atomic MIDI import transaction for both Arrangement and Piano Roll (one undo step).
            Revalidates `file` (when present) against `plan.scan`, commits exact previewed data, updates
            selection, and rolls back cleanly on any error. */
        core::Result importMidiPlan (const juce::File& file, const MidiImportPlan& plan,
                                     const MidiImportPlanRequest& request, MidiImportResult* outResult = nullptr);
        /** True when the General MIDI sounds can play (a SoundFont is installed). */
        [[nodiscard]] bool generalMidiAvailable() const;

        // Video (ADR-0051)
        /** Attaches a video (replacing any other) starting at the song start. One undo step.
            Returns what went wrong, or an empty string. */
        juce::String importVideo (const juce::File&);
        void removeVideo();
        /** Where the video's first frame plays, in song seconds. One undo step. */
        void setVideoStart (double songSeconds);
        /** Shows or hides the video lane and the player (saved with the song, not an undo step). */
        void setVideoShown (bool lane, bool player);
        /** Adds an audio file as a clip at `atBeat` on the track (a new track named after the
            file when the track does not exist). One undo step; nothing changes if it cannot be read. */
        core::Result importAudio (const juce::File&, double atBeat, model::Id trackId = model::invalidId);

        // Audio engine
        /** False after setEngineRunning (false): the device is closed and free for other apps. */
        [[nodiscard]] bool engineRunning() const;
        void setEngineRunning (bool);

        // Track freeze
        /** Renders the track's pattern clips to audio and plays that instead of the
            instruments (one undo step). Blocks while it renders. */
        core::Result freezeTrack (model::Id trackId);
        /** Renders a track's pattern clips to audio and puts the audio on a new audio track
            under it (one per mixer channel its instruments play on, so the channel effects
            still apply), then mutes the original. One undo step. ADR-0032. */
        core::Result bounceTrack (model::Id trackId);
        /** Back to live instruments (one undo step). The rendered files stay on disk. */
        void unfreezeTrack (model::Id trackId);
        [[nodiscard]] static juce::File freezeFolder();

        // Keys (ADR-0064): FL Studio keys or the classic set, an app setting
        [[nodiscard]] keys::Layout keyLayout() const noexcept { return layout; }
        /** Switches the key set; views and menus follow at once (onAppSettingChanged saves it). */
        void setKeyLayout (keys::Layout);
        /** What a key does in a view's scope under the current layout. */
        [[nodiscard]] std::optional<keys::Action> keyAction (keys::Scope scope, const juce::KeyPress& k) const
        {
            return keys::find (layout, scope, k);
        }

        // Pattern and Song mode (ADR-0064). Pattern mode plays the selected pattern alone, looped;
        // Song mode plays the arrangement. Not saved with the song; a new window starts in Song mode.
        [[nodiscard]] bool patternMode() const noexcept { return patternPlay; }
        void setPatternMode (bool);
        void toggleSongPatternMode() { setPatternMode (! patternPlay); }
        /** Selects the next (1) or previous (-1) pattern in the list; false at either end. */
        bool selectNeighbourPattern (int direction);
        /** FL's F4: selects the next empty pattern, adding one when none is empty (one undo step
            when it adds). Returns the pattern. */
        model::Id selectNextEmptyPattern();

        // Transport
        void togglePlay();
        void stop();               ///< stops; a second stop returns to the loop/song start
        void toggleRecord();
        void setPlayhead (double beat);
        void toggleLoop();
        void toggleMetronome();
        /** Silences every instrument (sustain off, all notes off, bend centre). */
        void panic();

        // Markers (ADR-0028)
        /** Adds a marker at the beat (one undo step); an empty name becomes "Marker N". */
        model::Id addMarker (double beat, std::string name = {});
        void renameMarker (model::Id, const std::string& name);
        void moveMarker (model::Id, double beat);
        void removeMarker (model::Id);
        /** Moves the playhead to the n-th marker (0-based); false when there is none. */
        bool goToMarker (int index);
        bool goToNextMarker();
        bool goToPreviousMarker();
        /** Interactive Song Map (BL-4, ADR-0184): atomically moves or duplicates a song section
            [fromBeat, toBeat) across all tracks, chords, lyrics, tempo points, markers and
            automation in a single undo step. */
        bool moveSongSection (double fromBeat, double toBeat, double destBeat);
        bool duplicateSongSection (double fromBeat, double toBeat, double insertAtBeat);

        // Recording options (ADR-0017, ADR-0034)
        /** Metronome clicks before recording starts from a stop. */
        void setCountIn (model::CountIn);
        [[nodiscard]] model::CountIn countIn() const noexcept { return countInSetting; }
        /** What recording over existing material does (ADR-0218): layer, tape or lanes. A
            recording keeps the mode it started with. The Punch Assistant ignores it. */
        void setRecordOver (model::RecordOver);
        [[nodiscard]] model::RecordOver recordOver() const noexcept { return recordOverSetting; }
        /** Whether the arrangement shows a track's takes as lanes under it: as the user last set it,
            else while recording in Lanes mode. A view choice, so it is not in the song or in undo. */
        [[nodiscard]] bool takeLanesShown (const model::Track&) const;
        void setTakeLanesShown (model::Id trackId, bool);
        /** Plays a take in [from, to), where it has sound (one undo step). False when it has none there. */
        bool useTake (model::Id trackId, model::Id groupId, double from, double to, model::Id takeId);
        /** Shows a take's notes in the piano roll and the rack, playing or not. False when it has none. */
        bool showTakeNotes (model::Id trackId, model::Id groupId, model::Id takeId);
        bool removeTake (model::Id trackId, model::Id groupId, model::Id takeId);   ///< one undo step
        /** Punch: record only inside the loop range. Punch and Loop exclude each other: turning
            one on turns the other off. Audio recorded there replaces the track's audio in the range. */
        void togglePunch();
        [[nodiscard]] bool punchEnabled() const noexcept { return punch; }
        /** Bars played before the punch-in when punch recording starts, and after the punch-out
            before recording stops by itself (0..4 each). */
        void setPunchRolls (int preRollBars, int postRollBars);
        [[nodiscard]] int preRollBars() const noexcept { return preRoll; }
        [[nodiscard]] int postRollBars() const noexcept { return postRoll; }

        // Punch Assistant session (P3-F02): reuses existing punch, pre-roll, count-in, and latency path.
        struct PunchSession
        {
            bool active = false;
            model::Id trackId = model::invalidId;
            model::Id groupId = model::invalidId;
            double fromBeat = 0.0;
            double toBeat = 0.0;
            model::Id candidateTakeId = model::invalidId;
        };
        [[nodiscard]] const PunchSession& punchSession() const noexcept { return punchState; }
        /** Stages a punch range from Comp Assistant or manual selection. NEVER starts recording. */
        void preparePunchSession (model::Id trackId, model::Id groupId, double fromBeat, double toBeat);
        /** Validates locks/input, applies clamped pre-roll & punch range, and invokes existing toggleRecord(). */
        core::Result startConfirmedPunchRecord();
        /** Commits candidateTakeId into the approved punch span (one undo step, preserving old comp). */
        bool keepPunchTake();
        /** Keeps the punch range and old comp intact for another explicit Record press. */
        void retryPunchTake();
        /** Leaves the old comp untouched and closes the Punch Assistant review state. */
        void cancelPunchSession (bool discardUnkeptTake = false);
        /** Moves recorded audio earlier (positive) or later (negative), on top of the latency the
            driver reports, in milliseconds (-500..500). */
        void setRecordOffsetMs (double ms);

        /** Loudness target for the master meter (LUFS, an app setting): -14, -16 or -23. */
        [[nodiscard]] float loudnessTarget() const noexcept { return loudnessTargetLufs; }
        void setLoudnessTarget (float lufs);
        /** Called when an app-wide setting changes here, so the app can save it. */
        std::function<void()> onAppSettingChanged;
        [[nodiscard]] double recordOffsetMs() const noexcept { return recordOffset; }
        /** Sets the loop (and punch) start or end at the playhead (keys I and O). */
        void setLoopInAtPlayhead();
        void setLoopOutAtPlayhead();

        /** What is being recorded right now, for the live preview on the track. */
        struct LivePreview
        {
            model::Id trackId = model::invalidId;      ///< where the audio goes
            model::Id noteTrackId = model::invalidId;  ///< where the notes go (ADR-0219)
            double fromBeat = 0.0;
            std::vector<std::pair<double, float>> peaks;   ///< input peak per timer tick, by beat
            std::vector<std::pair<double, float>> ghost;   ///< the previous loop pass, shown faint
            std::vector<model::MidiEventAt> midi;          ///< played so far (note ons and offs)
        };
        [[nodiscard]] const LivePreview& livePreview() const noexcept { return live; }
        /** Hear the audio input through a track's mixer channel and its effects. */
        void setTrackMonitor (model::Id trackId, model::InputMonitor mode);
        /** Which device inputs a track records and monitors (ADR-0047). */
        void setTrackInput (model::Id trackId, model::TrackInput);
        /** The device's active inputs, in order (empty without an input device). */
        [[nodiscard]] std::vector<std::string> inputNames() const;
        /** The device's active outputs, in order (empty without an output device). */
        [[nodiscard]] std::vector<std::string> outputNames() const;

        // Isolated Control Room / Monitor Bus (P2-1, ADR-0175): persisted per machine in app.settings,
        // applied strictly on the live audio output path and never leaking into offline export or stems.
        [[nodiscard]] dsp::ControlRoomState controlRoom() const noexcept { return controlRoomConfig; }
        void setControlRoom (dsp::ControlRoomState state);

        // Monitor-only Mr Translate (ADR-0200): shared reference coordinator, per-machine A/B & user
        // preset preferences (never dirtying the song or song undo), and live monitor state.
        struct MasterReference
        {
            juce::File file;
            juce::String name;
            std::shared_ptr<const juce::AudioBuffer<float>> audio;
            double sampleRate = 48000.0;
            float matchGainDb = -3.0f;       ///< -3.0 dB fallback until measured loudness match completes
            bool matchMeasured = false;
            std::uint64_t generation = 0;

            [[nodiscard]] bool valid() const noexcept
            {
                return audio != nullptr && audio->getNumSamples() > 0 && sampleRate > 0.0;
            }
        };

        [[nodiscard]] const MasterReference& masterReference() const noexcept { return masterRef; }
        void setMasterReference (const juce::File& file, const juce::String& name,
                                 std::shared_ptr<const juce::AudioBuffer<float>> audioBuf,
                                 double sampleRate, float matchGainDb = -3.0f, bool matchMeasured = false);
        void updateMasterReferenceMatchGain (float matchGainDb, bool matchMeasured);
        void clearMasterReference();

        [[nodiscard]] const TranslatePreferences& translatePreferences() const noexcept { return translatePrefs; }
        void setTranslatePreferences (TranslatePreferences prefs, bool persist = true);
        void keepTranslatePrefsInMemory() noexcept { translatePrefsInMemory = true; }

        void setTranslateState (const dsp::TranslateControlState& state);
        [[nodiscard]] dsp::TranslateControlState translateState() const noexcept { return audio.engineProcessor().translateState(); }
        void disengageTranslate();
        [[nodiscard]] dsp::TranslateTelemetry translateTelemetry() const noexcept { return audio.engineProcessor().translateTelemetry(); }
        int readTranslateAnalysisTap (dsp::TranslateMonitor::AnalysisTap& dst, int count) const
        {
            return audio.engineProcessor().readTranslateAnalysisTap (dst, count);
        }

        /** Single common coordinator to open/focus Mr Translate from Master > Verify or Control Room. */
        std::function<void()> onOpenMrTranslate;
        /** Notified whenever Studio disengages Mr Translate for safety (record, project change, etc.). */
        std::function<void()> onTranslateDisengaged;
        [[nodiscard]] bool isPlaying() const noexcept { return audio.projectPlayer().isPlaying(); }
        // MIDI keyboards (ADR-0220). Nothing is opened until watchMidiInputs() is called.
        /** Opens every MIDI input not listed in `off` (identifiers), and keeps trying the ones
            another program holds, saying so once and again when they are back. */
        void watchMidiInputs (juce::StringArray off);
        /** Tries now (the device list changed). */
        void checkMidiInputs();
        /** The user's choice for one input, from Setup. */
        void setMidiInputWanted (const juce::String& identifier, bool wanted);
        [[nodiscard]] bool midiInputWanted (const juce::String& identifier) const { return ! midiInputsOff.contains (identifier); }
        [[nodiscard]] const juce::StringArray& unwantedMidiInputs() const noexcept { return midiInputsOff; }
        [[nodiscard]] const engine::MidiInputWatch& midiInputWatch() const noexcept { return midiWatch; }
        /** "MPK mini is being used by another program...", or empty when every keyboard is open. */
        [[nodiscard]] juce::String midiInputWarning() const;
        /** The text, followed by that warning when there is one. */
        [[nodiscard]] juce::String withMidiWarning (const juce::String& text) const
        {
            const auto warning = midiInputWarning();
            return warning.isEmpty() ? text : text.trimCharactersAtEnd (".") + ". " + warning;
        }
        /** Lists the plugged-in inputs. A test gives its own, with midiWatchForTest(). */
        std::function<juce::Array<juce::MidiDeviceInfo>()> availableMidiInputs { [] { return juce::MidiInput::getAvailableDevices(); } };
        [[nodiscard]] engine::MidiInputWatch& midiWatchForTest() noexcept { return midiWatch; }

        [[nodiscard]] bool isRecording() const noexcept { return recordingTrack != model::invalidId || patternRecording; }

        // FL-style recording (ADR-0072)
        /** FL's record filter: what Record takes. Off for audio leaves the input alone; off for
            notes ignores MIDI played while recording. A session setting, like the count-in. */
        struct RecordFilter
        {
            bool audio = true, notes = true;
        };
        void setRecordFilter (RecordFilter);
        [[nodiscard]] RecordFilter recordFilter() const noexcept { return filter; }
        /** Input quantize: recorded note starts snap to this grid in beats (0 = off). */
        void setInputQuantize (double gridBeats);
        [[nodiscard]] double inputQuantize() const noexcept { return inputGrid; }
        /** Pattern mode: record on past the pattern's end until stopped, and grow it (ADR-0221).
            Off, or in a pattern with rack steps: loop it and add notes on every pass. */
        void setPatternRunsOn (bool on);
        [[nodiscard]] bool patternRunsOn() const noexcept { return patternRunsOnSetting; }
        /** True while a recording runs on like that. */
        [[nodiscard]] bool isPatternRunningOn() const noexcept { return patternRunningOn; }
        /** After a clip's end was dragged: its piano roll pattern becomes as long as the clip. */
        void followClipLength (model::Id clipId);
        /** FL's Cancel recording: stops, deletes the recorded file and keeps nothing played. */
        void cancelRecording();
        /** FL's "Dump score log to selected pattern": what was played on the computer keyboard or
            a MIDI device in the last `minutes` (2 to 30), each instrument its own notes, into the
            selected pattern (one undo step). The log is always on and kept in memory only, for
            30 minutes, until the app closes. Returns how many notes were added. */
        int dumpScoreLog (double minutes);
        void clearScoreLog();
        /** Seconds of playing the score log holds. */
        [[nodiscard]] double scoreLogLength() const noexcept;

        // Two-microphone Phase Align (P3-E03, ADR-0173): reversible clip-offset + polarity
        // on Target B while keeping Reference A fixed and avoiding duplicate compensation.
        struct PhaseAlignTargetSnapshot
        {
            model::Id targetTrackId = model::invalidId;
            std::vector<model::Clip> clips;
            std::vector<model::TakeGroup> takeGroups;
            bool invertPolarity = false;
            bool valid = false;
        };
        [[nodiscard]] PhaseAlignTargetSnapshot capturePhaseAlignBaseline (model::Id targetTrackId) const;
        core::Result applyPhaseAlign (model::Id referenceTrackId, model::Id targetTrackId,
                                      int shiftSamples, double sampleRate, bool invertPolarity,
                                      const PhaseAlignTargetSnapshot* baseline = nullptr);
        core::Result resetPhaseAlign (const PhaseAlignTargetSnapshot& baseline);

        // Monophonic Lead-to-Double Vocal Align (P3-D01, ADR-0174): non-destructive local
        // pitch-preserving time alignment applied to one or more selected Doubles in 1 undo step.
        // Strictly separate from fixed microphone Phase Align (P3-E03); preserves Lead & raw WAVs.
        struct VocalAlignRenderTarget
        {
            model::Id doubleTrackId = model::invalidId;
            juce::AudioBuffer<float> alignedBuffer;
            double sampleRate = 48000.0;
            double fromBeat = 0.0;
            double toBeat = 0.0;
            double strength = 1.0;
        };
        core::Result applyVocalAlign (model::Id leadTrackId,
                                      const std::vector<VocalAlignRenderTarget>& targets);

        /** The audio logger (ADR-0084, FL's audio logger): the last minutes of what the master
            played, kept in memory only (never saved, gone when the app closes), so a take nobody
            recorded can still be kept. Settings live in app.settings. */
        struct AudioLoggerSettings
        {
            bool on = true;
            int minutes = 2;            ///< 1, 2, 5 or 10
            bool beforeEffects = true;  ///< before the master's effects and fader (so a saved take plays back through them once)
            bool operator== (const AudioLoggerSettings&) const = default;
        };
        [[nodiscard]] AudioLoggerSettings audioLogger() const noexcept { return loggerSettings; }
        void setAudioLogger (AudioLoggerSettings);
        /** Seconds the logger holds now. */
        [[nodiscard]] double audioLogSeconds() const noexcept;
        /** Saves the last `minutes` (quiet edges dropped) as a WAV in the song's audio folder,
            or to `target` when given. With `addTrack`, the file also lands on a new audio track
            at the playhead (one undo step). Fails when nothing audible was logged. */
        core::Result saveAudioLog (double minutes, bool addTrack, const juce::File& target = {});
        void clearAudioLog();

        // Retrospective physical-input record (P3-F01): independent from master AudioLog and MIDI score log.
        // Defaults strictly OFF and never silently re-enables capture.
        struct InputHistorySettings
        {
            bool enabled = false;        ///< always defaults OFF
            int firstInput = 0;          ///< 0-based physical input channel
            int numChannels = 1;         ///< 1 = mono mic, 2 = stereo pair
            int seconds = 60;            ///< bounded RAM window: 30, 60, 120 or 300 s
            bool operator== (const InputHistorySettings&) const = default;
        };
        enum class RetrospectivePlacement
        {
            originalIfAvailable,
            playhead,
        };
        struct RetrospectiveRecoveryResult
        {
            core::Result result = core::Result::failure ("Not recovered.");
            model::Id trackId = model::invalidId;
            model::Id groupId = model::invalidId;
            model::Id takeId = model::invalidId;
            juce::File file;
            double startBeat = 0.0;
            bool usedOriginalPlacement = false;
        };
        [[nodiscard]] InputHistorySettings inputHistorySettings() const noexcept { return inputHistoryConfig; }
        void setInputHistorySettings (InputHistorySettings);
        [[nodiscard]] bool isInputHistoryCapturing() const noexcept;
        [[nodiscard]] double inputHistorySeconds() const noexcept;
        [[nodiscard]] std::uint64_t inputHistoryMemoryBytes() const noexcept;
        [[nodiscard]] bool inputHistoryHasGaps() const noexcept;
        [[nodiscard]] juce::String inputHistorySourceLabel() const;
        void clearInputHistory();
        [[nodiscard]] dsp::InputHistorySnapshot snapshotInputHistory();
        /** Writes WAV ONLY when called explicitly, adds one undoable take preserving any existing comp,
            and applies latency compensation once for original placement. Refuses ranges crossing a gap. */
        RetrospectiveRecoveryResult recoverInputHistoryRange (const dsp::InputHistorySnapshot& snapshot,
                                                              std::int64_t startFrame,
                                                              std::int64_t endFrame,
                                                              RetrospectivePlacement placement,
                                                              model::Id targetTrackId = model::invalidId,
                                                              const juce::File& targetFile = {});

        /** The typing keyboard (Ctrl+T): letter keys play the selected instrument in every view
            (A is C, W is C#..., Z and X change the octave). Text fields still take their keys. */
        [[nodiscard]] bool typingKeyboard() const noexcept { return typing; }
        void setTypingKeyboard (bool);
        /** Views call this first in keyPressed: true when the typing keyboard played the key. */
        bool typingKey (const juce::KeyPress&);
        [[nodiscard]] int typingBaseKey() const noexcept { return typingBase; }
        /** Notes held on the typing keyboard stop (focus lost, typing turned off). */
        void releaseTypedKeys();
        /** Stops the notes of letters no longer held (views call it from keyStateChanged; the
            timer also polls). True when one stopped. */
        bool liftTypedKeys();

        // Arrangements (ADR-0072), each one undo step
        bool switchArrangement (int index);
        int addArrangement (const std::string& name, bool clone);
        bool renameArrangement (int index, const std::string& name);
        bool removeArrangement (int index);
        /** Merges another arrangement into the shown one (arrangements::merge, ADR-0083), one undo
            step. Says what happened in the status line. */
        bool mergeArrangement (int source, bool atPlayhead, bool atEnd, int mode);
        /** FL's Consolidate (Ctrl+Alt+C): renders the clips (pattern and audio) to one audio clip on
            a new track under the topmost one, playing to the master from the selection start (or
            the song start), and mutes the clips. Blocks while it renders. One undo step. */
        core::Result consolidate (const std::vector<model::Id>& clips, bool fromSongStart);
        /** Merges 2+ selected Arrangement MIDI pattern clips into an independent clip in one atomic undo step. */
        core::Result mergeMidiClips (const model::ClipMergeRequest& request, model::ClipMergeResult* outResult = nullptr);
        // Automation clips (ADR-0085), each one undo step
        /** A new automation clip for a control: a flat curve at the control's value now, from
            the playhead's bar to the end of the song, on the "Automation" track. Returns the clip. */
        model::Id addAutomationClip (model::AutomationTarget, int channel, model::Id effectId, const std::string& param,
                                     const std::string& label, int sendTarget = -1);
        /** Moves a lane's points into an automation clip (autoclips::fromLane). Returns the clip. */
        model::Id convertLaneToClip (model::Id laneId);
        /** Gives an automation clip a curve of its own. Returns the new curve. */
        model::Id makeAutomationClipUnique (model::Id clipId);

        // Mix Snapshots (BL-3, ADR-0183), each a single undo step
        model::Id captureMixSnapshot (const juce::String& name);
        bool recallMixSnapshot (model::Id id);
        bool renameMixSnapshot (model::Id id, const juce::String& name);
        bool deleteMixSnapshot (model::Id id);

        /** Splits a pattern by channel (see arrangements::splitByChannel), one undo step. */
        int splitPatternByChannel (model::Id patternId);
        [[nodiscard]] double playhead() const noexcept { return audio.projectPlayer().playheadBeat(); }

        // Files
        /** Replaces the song with an empty or demo song that carries `info` (ADR-0058). */
        void newSong (bool demo, const model::SongInfo& info = {});
        /** Changes the song info as one undo step. */
        void setSongInfo (const model::SongInfo&);
        /** Song info and the starting tempo committed together as one undo step (ADR-0202).
            The tempo goes through Project::setTempo, the same command as the transport tempo,
            so later tempo points and audio clip lengths behave exactly as there. Unchanged
            values add no undo step. Returns true when anything changed. */
        bool setSongInfoAndTempo (const model::SongInfo&, double startingBpm);
        /** As above, plus the lyrics sheet text in the same undo step (ADR-0203). The sheet goes
            through lyrics::setSheetText, so a locked sheet keeps its text whatever the draft says. */
        bool setSongInfoTempoAndSheet (const model::SongInfo&, double startingBpm, const std::string& sheetText);
        /** Changes the sheet text as one undo step; refused (false) while the sheet is locked. */
        bool setLyricsSheetText (const std::string& text);
        /** Locks or unlocks the sheet as one undo step. Locking first stores `textBeforeLock`
            when given (the dialog's unsaved draft), so what is locked is what the user sees. */
        bool setLyricsSheetLocked (bool locked, const std::string* textBeforeLock = nullptr);
        /** Applies a placement plan to the lyrics lane as one undo step and shows the lane. */
        int placeLyricsSheet (const model::lyrics::PlacementPlan&);
        /** The song info's key (ADR-0060), or nothing when the song has none yet. */
        [[nodiscard]] std::optional<model::scale::SongKey> songKey() const;
        /** Sets (or clears) the song info's key as one undo step. Notes stay where they are. */
        void setSongKey (std::optional<model::scale::SongKey>);
        /** Sets the key and moves the pitched notes from the current key to it, as one undo step.
            Without a current key it only sets the key. Returns how many notes moved. */
        int moveSongToKey (model::scale::SongKey);
        core::Result saveTo (const juce::File&);
        core::Result openFrom (const juce::File&, bool safeWithoutThirdParty = false);
        [[nodiscard]] const juce::File& file() const noexcept { return currentFile; }

        // FL plan step 7 (ADR-0075): templates, zipped projects and the undo history list.
        /** Replaces the song with `start` (a template), carrying `info`. Not an undo step. */
        void newSongFrom (model::Project start, const model::SongInfo& info = {});
        /** The user's song templates: Music/Music Studio/Templates. */
        [[nodiscard]] juce::File templatesFolder() const;
        /** Saves the song as a template named `name` (song info, chats and the file stay out). */
        core::Result saveAsTemplate (const juce::String& name);
        /** Saves the song with its media in one zip. Does not change the current file. */
        core::Result saveZipped (const juce::File& zip, ZipReport& report);
        /** Unpacks a zipped project next to it and opens the song inside. */
        core::Result openZipped (const juce::File& zip);

        /** The undo history as a list of steps, oldest first: the name of each step (what it
            changed) and which state is the current one. names[0] is the oldest state kept. */
        struct History
        {
            juce::StringArray names;
            int current = 0;
        };
        [[nodiscard]] History history() const;
        /** Goes back or forward to state `index` of history() in one move. */
        bool jumpToHistory (int index);
        /** The song info's title, else the file name, else "Untitled song". */
        [[nodiscard]] juce::String songTitle() const;
        [[nodiscard]] juce::File recordingsFolder() const;

        /** The co-producer's chats for this song (ADR-0046): kept in the song file but outside
            the model, so undo never touches them. An array of { title, created, messages }. */
        [[nodiscard]] const juce::var& assistantChats() const noexcept { return chats; }
        /** Stores the chats and marks the song as changed, so they are saved and autosaved. */
        void setAssistantChats (const juce::var& chatsToKeep);
        /** Changes each time another song (new, open, recover) replaces the current one. */
        [[nodiscard]] int songGeneration() const noexcept { return generation; }

        // Autosave and crash recovery (off until enableAutosave, so --render and
        // --screenshots runs never touch the user's recovery files).
        void enableAutosave (juce::File folder = SessionRecovery::defaultFolder());
        [[nodiscard]] bool autosaveEnabled() const noexcept { return recovery != nullptr; }
        /** Writes the recovery copy now if there are unsaved changes it does not hold yet. */
        void autosaveNow();
        [[nodiscard]] juce::Time lastAutosave() const noexcept;
        /** Songs left by a session that crashed or was killed, newest first. */
        [[nodiscard]] std::vector<SessionRecovery::Entry> recoverableSessions() const;
        /** Opens a recovered song as unsaved changes on top of the file it came from. */
        core::Result recover (const SessionRecovery::Entry&, bool safeWithoutThirdParty = false);
        void discardRecovered (const SessionRecovery::Entry&);
        static constexpr int autosaveIntervalMs = 30000;

        /** Renders the song (or its loop range when loop is on) to a 24-bit WAV, offline,
            with its own player instance so live playback is untouched. */
        core::Result exportWav (const juce::File&, double sampleRate = 48000.0);

        // Status line for the UI (device, warnings)
        [[nodiscard]] juce::String statusText() const;
        [[nodiscard]] juce::String lastMessage() const { return message; }
        void setMessage (const juce::String& m);

        void addListener (Listener* l)    { listeners.add (l); }
        void removeListener (Listener* l) { listeners.remove (l); }

        // Sample library (ADR-0095)
        /** Every drum sample and loop in the sample folders, sorted, with the user's corrections. */
        [[nodiscard]] const sampleLibrary::Library& sampleLibrary() const noexcept { return samples; }
        /** Scans Music/Music Studio and the Setup > Files sample folders in the background; only new
            and changed files are measured. Listeners hear libraryChanged() when it is done. */
        void scanSamples();
        void stopSampleScan();
        [[nodiscard]] bool isScanningSamples() const noexcept { return sampleScanner != nullptr; }
        /** "Sorting samples: 12 of 300", or empty. */
        [[nodiscard]] juce::String sampleScanStatus() const;
        /** The user's category for a file; saved at once and kept on every rescan. */
        void correctSample (const juce::String& path, model::samples::Category);
        /** Replaces the library without saving it (screenshots and tests). */
        void setSampleLibraryInMemory (sampleLibrary::Library lib);
        /** The folders the sample scan looks in. */
        [[nodiscard]] juce::Array<juce::File> sampleFolders() const;

        // Find similar sounds (ADR-0158)
        /** Starts a background similarity search for `target` across the user's sample folders. */
        void findSimilarSamples (const juce::File& target);
        /** Cancels a running similarity search and leaves existing library/tags untouched. */
        void cancelSimilarSearch();
        /** Leaves similar-results mode in the browser. */
        void clearSimilarSearch();
        [[nodiscard]] bool isSearchingSimilar() const noexcept { return similarityJob != nullptr; }
        [[nodiscard]] bool hasSimilarMode() const noexcept { return similarActive; }
        [[nodiscard]] juce::String similarSearchStatus() const;
        [[nodiscard]] const juce::File& similarTargetFile() const noexcept { return similarTarget; }
        [[nodiscard]] const std::vector<model::samples::SimilarMatch>& similarMatches() const noexcept { return similarResults; }
        [[nodiscard]] const juce::String& similarError() const noexcept { return similarErrorText; }
        /** Populates similar-sound results without scanning disk (screenshots and UI tests). */
        void setSimilarResultsInMemory (const juce::File& target, std::vector<model::samples::SimilarMatch> matches);

        // Signal chains and default buses (ADR-0093)
        [[nodiscard]] juce::File signalChainsFolder() const { return userLibraryFolder().getChildFile ("Signal chains"); }
        /** Reads the user's chains file (or the built-in one); problems go to the log and status bar. */
        void reloadSignalChains();
        /** The chains a new channel of the open song gets: the factory set in a song made with it. */
        [[nodiscard]] const model::chains::ChainSet& signalChains() const noexcept { return factoryRouting && ! factoryRoutingHere() ? earlierSet : chainSet; }
        /** On: new channels (an imported audio file, a new instrument, an imported MIDI file) get
            their role's chain and default bus. Off: only "Set up chains and buses" does. */
        void setAutoChains (bool on) noexcept { autoChains = on; }
        /** "New factory routing" (ADR-0215): the factory chains, groups and returns instead of the
            earlier set, in songs made with it. The app turns it on unless the user turned it off. */
        static constexpr bool factoryRoutingByDefault = true;
        void setFactoryRouting (bool on);
        [[nodiscard]] bool factoryRoutingOn() const noexcept { return factoryRouting; }
        /** On, and the open song is one made with it. An earlier song keeps the earlier chains on
            its new channels, so it stays readable by the builds that made it. */
        [[nodiscard]] bool factoryRoutingHere() const noexcept { return factoryRouting && song.roleRules == model::RoleRules::catalog; }
        /** The role rules a song started now gets. A user's template is a song and keeps its own. */
        [[nodiscard]] model::RoleRules newSongRules() const noexcept { return factoryRouting ? model::RoleRules::catalog : model::RoleRules::original; }
        [[nodiscard]] bool autoChainsOn() const noexcept { return autoChains; }
        /** Loads chains and buses on these channels, inside the current undo step; untouched
            channels only (SignalChains.h). Says what it did in the status bar when it did something. */
        model::chains::Report applySignalChains (const std::vector<int>& channels, model::chains::Options = {});
        /** When chains load automatically: applySignalChains() on channels from `mixerSizeBefore` up. */
        void autoChainNewChannels (size_t mixerSizeBefore);
        /** Channels whose role would differ under the approved instrument roles (ADR-0215), as
            "Channel: Piano becomes Keys". Empty when the song uses them already or nothing differs. */
        [[nodiscard]] juce::StringArray newRoleChanges() const;
        /** Saves a copy of the song that uses the approved instrument roles. The open song and its
            file stay as they are, and a file that exists is never replaced. */
        core::Result saveCopyWithNewRoles (const juce::File& target);

        /** What switchChain() would do, worked out on a copy: nothing in the song changes. */
        struct SwitchPreview
        {
            model::chains::SwitchReport report;   ///< with the lists the user has to agree to
            model::Project after;                 ///< the song as it would be; the same as now when refused
        };
        [[nodiscard]] SwitchPreview previewSwitch (int channel, const model::chains::ChainPick&, model::chains::Options = {}) const;
        [[nodiscard]] SwitchPreview previewReturn (const std::string& returnId, const std::string& variantId) const;
        /** The user's own chain for the channel's role, from their chains file. It loads only where
            applyFactory() would load it: on a channel with no effects and no factory chain. */
        [[nodiscard]] SwitchPreview previewOwnChain (int channel, model::chains::Options = {}) const;
        model::chains::SwitchReport applyOwnChain (int channel, model::chains::Options = {});
        /** Roles whose chain comes from the user's file. Empty while factory routing is off. */
        [[nodiscard]] const std::vector<std::string>& personalChainRoles() const noexcept { return personalRoles; }
        /** What to do before turning Vocal PitchTune on. The app never turns it on by itself. */
        [[nodiscard]] static juce::String pitchTuneHint (bool songHasKey)
        {
            return songHasKey ? "Ready. Turn on after checking a single voice." : "Set the song key first.";
        }
        /** Puts another factory chain or variant on a channel, as one undo step (ADR-0215). When it
            would replace something of the user's, nothing changes and the report lists it: show
            that, then call again with `yes`. */
        model::chains::SwitchReport switchChain (int channel, const model::chains::ChainPick&, bool yes = false, model::chains::Options = {});
        /** The same for a shared return; an empty variant goes back to the return itself. */
        model::chains::SwitchReport switchReturn (const std::string& returnId, const std::string& variantId, bool yes = false);
        /** Says so when an edit took away the channel that keyed a factory effect. */
        void noteMissingKeys();
        /** The whole song as one undo step (the mixer's Signal chains menu). */
        void setUpSignalChains (model::chains::Options = {});

        // Library
        [[nodiscard]] juce::File userLibraryFolder() const;
        /** The General MIDI SoundFont: $MS_SOUNDFONT, the copy bundled with the app, or the
            first .sf2 in Music/Music Studio/Sounds. Invalid when there is none. */
        [[nodiscard]] static juce::File findGeneralMidiSoundFont();

    private:
        [[nodiscard]] static juce::File sampleLibraryFile();
        void pollSampleScan();
        void pollSimilarSearch();
        sampleLibrary::Library samples;
        std::unique_ptr<sampleLibrary::Scanner> sampleScanner;
        bool samplesInMemory = false;
        std::unique_ptr<sampleLibrary::SimilarityJob> similarityJob;
        bool similarActive = false;
        juce::File similarTarget;
        std::vector<model::samples::SimilarMatch> similarResults;
        juce::String similarErrorText;

        model::chains::ChainSet chainSet;
        model::chains::ChainSet earlierSet;   ///< while factory routing is on: what an earlier song's new channels get
        bool autoChains = true;
        std::vector<std::string> personalRoles;
        bool factoryRouting = false;
        size_t keysMissing = 0;       ///< effects off for want of a key, as last counted
        [[nodiscard]] std::string pluginNamed (const std::string& name) const;
        model::chains::SwitchReport finishSwitch (model::Project before, model::chains::SwitchReport);
        juce::String keyWarning;      ///< said on the next timer tick, after the edit's own message
        [[nodiscard]] juce::String describe (const model::chains::Report&) const;

        void timerCallback() override;
        /** Sizes the logger for the device's rate (on start, on a rate change, on a settings change). */
        void applyAudioLogger();
        AudioLoggerSettings loggerSettings;
        double loggerRate = 0.0;
        [[nodiscard]] static juce::File browserLibraryFile();
        void pushToEngine();
        void attachToSong();
        void songChanged();
        /** Re-stretches tempo-matched clips whose tempo changed (part of the same undo step). */
        void refitTempoClips();
        void replaceProject (model::Project&&, juce::var chatsForSong = {});
        /** Song-file data outside the model (see ProjectFile extraKeys). */
        [[nodiscard]] juce::var songExtras() const;
        void validateSelection();
        void finishRecording();
        void startPatternRecording();
        void finishPatternRecording();
        void drainScoreLog();
        void pollLooper();
        void pollAutomation();
        std::map<model::Id, model::AutomationWriter> automationWriters;
        std::set<model::Id> touchedLanes;
        /** The pad's file stretched to the song tempo (arrangement clips play at the file's speed). */
        std::string fittedPadFile (int pad, const model::LooperPad&);

        // Looper performance capture (ADR-0037)
        std::vector<model::looper::PadEvent> perfEvents;
        std::vector<model::looper::FileChange> perfFiles;
        std::vector<std::string> perfInitialFiles;
        bool perfRunning = false;
        bool looperFreeTake = false;   // the recording in progress is a free first loop
        /** Loop and punch recordings: one take per pass, added to the range's take group. */
        void finishAsTakes (model::Id audioTrackId, model::Id noteTrackId, double endBeat, int wraps);
        void placeTakes (model::Id trackId, double endBeat, int wraps, const std::vector<model::PassSlice>& audioPasses,
                         const std::map<int, std::vector<model::RecordedNote>>& midiPasses,
                         std::map<int, std::vector<model::RecordedControl>> controlPasses, double latencySeconds);
        /** Puts a finished recording on the track by the Tape or Lanes rule (ADR-0218). When it
            cannot be placed the clips are added as they are and this returns false. */
        bool placeRecordedOver (model::Id trackId, double from, double to, const std::vector<model::Clip>& recorded);
        void clearAutosave();

        mutable engine::JuceAudioEngine audio;  // const queries read engine state
        model::Project song;
        juce::File currentFile;
        bool dirty = false;
        juce::var chats;        // co-producer chats saved with the song
        int generation = 0;

        enum class HistoryKind { audio, routingLayout };
        std::deque<model::Project> undoStack, redoStack;
        std::deque<HistoryKind> undoKinds, redoKinds;
        std::deque<std::string> undoLabels, redoLabels;
        static constexpr size_t maxUndo = 200;
        size_t undoDropped = 0;   ///< steps that fell off the old end

        model::Id patternSel = model::invalidId, instrumentSel = model::invalidId,
                  trackSel = model::invalidId, clipSel = model::invalidId, chordSel = model::invalidId;

        engine::MidiInputWatch midiWatch;
        juce::StringArray midiInputsOff;
        bool watchingMidi = false;
        juce::uint32 lastMidiCheck = 0;
        static constexpr juce::uint32 midiCheckMs = 3000;

        model::Id recordingTrack = model::invalidId;
        model::Id recordingNoteTrack = model::invalidId;    // where the notes go: the instrument's own track (ADR-0219)
        model::Id recordingInstrument = model::invalidId;   // MIDI goes to this instrument's take
        bool recordingAudio = false;                         // false: MIDI only (no audio input)
        double recordMidiFrom = 0.0;                          // where the song starts (after any count-in)
        model::CountIn countInSetting = model::CountIn::off;
        model::RecordOver recordOverSetting = model::RecordOver::layer, recordingOver = model::RecordOver::layer;
        std::map<model::Id, bool> takeLanesChoice;   ///< tracks whose take lanes the user showed or hid
        float loudnessTargetLufs = -14.0f;
        bool punch = false;
        int preRoll = 1, postRoll = 0;
        double recordOffset = 0.0;
        LivePreview live;
        /** Driver round trip plus the user's offset, in seconds (may be negative). */
        [[nodiscard]] double recordLatencySeconds() const;
        bool recordPunch = false;                            // punch was on when this take started
        bool patternRunsOnSetting = true, patternRunningOn = false;
        bool patternRecording = false;                       // recording into the selected pattern (Pattern mode)
        model::Id recordingPattern = model::invalidId;
        RecordFilter filter;
        double inputGrid = 0.0;
        std::deque<model::ScoreEvent> scoreLog;              // the always-on score log (ADR-0072)
        bool typing = false;
        int typingBase = 60;                                 // the key A plays (C4)
        std::map<int, int> typedKeys;                        // key code -> MIDI key held
        std::vector<model::MidiEventAt> recordedMidi;        // drained from the engine while recording
        void drainRecordedMidi();
        void updateLivePreview();   ///< input peaks for the preview, and the punch post-roll stop
        juce::File recordingFile;
        double recordStartFallback = 0.0;
        bool lastPlaying = false;
        // Clip launcher (ADR-0086)
        model::launch::Session launchState;
        model::Project launchBefore;   ///< the song before the first launch (the undo step)
        bool launchActive = false;
        bool launchLoopWas = false;
        void beginPerformance();
        void endPerformance();
        void abandonPerformance() noexcept;   ///< the song was replaced: forget what was playing
        void pollLaunch();
        [[nodiscard]] double launchPoint() const;
        double endWatchBeat = -1.0;     // playhead at the last timer tick while playing (-1 = stopped)
        bool stoppedAtEnd = false;      // the transport stopped itself at the song's end
        /** Stops the transport when the playhead passes the end of the last clip (ADR-0056). */
        void stopAtSongEnd();
        juce::String message;
        juce::String deviceError;
        keys::Layout layout = keys::Layout::fl;
        bool patternPlay = false;
        double songPlayheadBeforePattern = 0.0;   // where Song mode picks up again
        setup::Folders userFolders;

        juce::ListenerList<Listener> listeners;

        browser::Library library;
        juce::AudioFormatManager previewFormats;

        class ChordIndexJob;
        friend class ChordIndexJob;
        std::unique_ptr<ChordIndexJob> chordJob;
        std::optional<chordlib::Index> chordIndex;
        bool chordIndexRunning = false;
        std::optional<std::vector<model::harmony::Progression>> progressions;
        bool progressionsInMemory = false;
        void chordIndexFinished (chordlib::Index);

        class TempoRefitJob;
        friend class TempoRefitJob;
        struct TempoRefitTask
        {
            model::Id clipId = model::invalidId;
            model::Clip clipCopy;
            double targetBpm = 120.0;
        };
        struct TempoRefitOutcome
        {
            model::Id clipId = model::invalidId;
            std::string tempoSourceFile;
            double sourceBpm = 0.0;
            std::string audioFile;
            double audioOffsetSeconds = 0.0;
            double fittedBpm = 0.0;
            std::string error;
        };
        std::unique_ptr<TempoRefitJob> tempoRefitJob;
        bool tempoRefitRunning = false;
        std::uint64_t tempoRefitGeneration = 0;
        void applyTempoRefitOutcomes (std::uint64_t gen, std::vector<TempoRefitOutcome> outcomes);

        engine::PluginCatalog plugins;
        engine::PluginPolicy policy;
        bool safeModeThirdParty = false;
        bool scanTruncated = false;
        std::vector<engine::ScanRootStatus> lastScanRoots;
        std::unique_ptr<engine::PluginScanner> scanner;
        std::unique_ptr<juce::Thread> retestThread;
        std::shared_ptr<std::atomic<bool>> studioAlive = std::make_shared<std::atomic<bool>> (true);
        std::atomic<bool> retestRunning { false };
        std::atomic<int> activeRenderJobs { 0 };
        std::atomic<int> activePitchTuneRenders { 0 };
        std::uint64_t catalogRemovalEpoch = 0;
        std::set<juce::String> removedSinceLastScan;
        juce::String scanStatus;
        bool scanAgain = false, scanAgainEverything = false;
        void applyPluginLoadPolicy();
        void savePluginPolicy();
        void startPluginScan (juce::Array<juce::File> roots, bool everything, bool partialRootsOnly);

        std::optional<model::Clip> clipboard;
        AudioClipboard audioBoard;
        std::unique_ptr<SessionRecovery> recovery;
        std::uint64_t editCount = 0, autosavedEdit = 0;   // edits since start, and the one autosaved
        bool autosaveHasCopy = false;
        juce::uint32 lastAutosaveCheck = 0;

        // Retrospective input history state (P3-F01)
        InputHistorySettings inputHistoryConfig;
        dsp::ControlRoomState controlRoomConfig;
        TranslatePreferences translatePrefs;
        bool translatePrefsInMemory = false;
        MasterReference masterRef;
        std::uint64_t masterRefGeneration = 0;
        void publishTranslateReferenceBuffer();
        juce::String lastInputHistoryDeviceKey;
        void applyInputHistory();
        void pollInputHistory();

        // Punch Assistant session (P3-F02)
        PunchSession punchState;
    };
}
