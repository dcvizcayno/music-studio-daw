#pragma once

#include <ms/engine/AudioEngine.h>
#include <ms/engine/HostedPlugin.h>
#include <ms/engine/PluginPolicy.h>
#include <ms/dsp/AudioLog.h>
#include <ms/dsp/ChannelStrip.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/Interpolation.h>
#include <ms/dsp/Loudness.h>
#include <ms/dsp/MrInstrumentEngine.h>
#include <ms/dsp/TranslateMonitor.h>
#include <ms/model/Project.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ms::engine
{
    /** A decoded audio file held in memory, plus a compact per-channel min/max/RMS overview for waveform drawing. */
    struct AudioAsset
    {
        static constexpr int framesPerPeak = 256;

        /** Compact 3-byte per-channel peak and RMS entry (ADR-0129).
            Maps [-1, +1] to [-126, +126] (0.008 resolution, sub-pixel on normal rows)
            and reserves +/-127 for samples above 0 dBFS so clip caps stay accurate. */
        struct PeakStats
        {
            std::int8_t loQ = 0;
            std::int8_t hiQ = 0;
            std::uint8_t rmsQ = 0;

            static std::int8_t packSigned (float v) noexcept
            {
                if (v > 1.0f) return 127;
                if (v < -1.0f) return -127;
                return static_cast<std::int8_t> (std::lround (v * 126.0f));
            }
            static std::uint8_t packRms (float v) noexcept
            {
                if (v <= 0.0f) return 0;
                if (v >= 1.0f) return 255;
                return static_cast<std::uint8_t> (std::lround (v * 255.0f));
            }
            static PeakStats pack (float lo, float hi, float rms) noexcept
            {
                return { packSigned (lo), packSigned (hi), packRms (rms) };
            }
            [[nodiscard]] float lo() const noexcept { return loQ == -127 ? -1.01f : static_cast<float> (loQ) / 126.0f; }
            [[nodiscard]] float hi() const noexcept { return hiQ == 127 ? 1.01f : static_cast<float> (hiQ) / 126.0f; }
            [[nodiscard]] float rms() const noexcept { return static_cast<float> (rmsQ) / 255.0f; }
        };

        juce::AudioBuffer<float> buffer;   ///< 1 or 2 channels
        double sampleRate = 44100.0;
        std::array<std::vector<PeakStats>, 2> channelPeaks; ///< channel 0 always populated; channel 1 when stereo
        bool loopHint = false;             ///< the file says it is a loop (ACID or sampler loop chunk)
        /** Long files are played from disk (ADR-0120): `buffer` then points at memory-mapped cache
            files that `backing` keeps open, and this is their size. 0 for audio held in memory. */
        std::int64_t streamedBytes = 0;
        std::shared_ptr<void> backing;

        [[nodiscard]] double lengthSeconds() const noexcept
        {
            return sampleRate > 0.0 ? buffer.getNumSamples() / sampleRate : 0.0;
        }
    };

    /** Mr Drummer's pads as they are played (ADR-0226): hits so far and the last velocity, per pad. */
    struct DrummerHits
    {
        std::array<std::uint32_t, static_cast<size_t> (model::drummer::padCount)> counts {};
        std::array<int, static_cast<size_t> (model::drummer::padCount)> velocities {};
    };

    /** Plays a model::Project: pattern clips through instruments, audio clips from
        memory, a 125-channel mixer with effects, sends, buses and sidechain keys,
        metering (peak per channel, EBU R 128 loudness on the master) and a metronome.

        Threading:
        - setProject() and every other public method except process() are for the
          message thread (prepare/release may also come from the device thread).
        - setProject() compiles an immutable snapshot (sorted note events, resolved
          pointers, mixer values) and publishes it with one atomic store. The audio
          thread never locks and never frees: retired snapshots are deleted by
          collectGarbage() on the message thread once the audio thread has moved on.
        - Instruments, inserts and audio files persist across snapshots (cached by id
          or path), so editing never restarts a plugin or reloads a file. */
    class ProjectPlayer
    {
    public:
        static constexpr int numChannels = model::Project::maxMixerChannels;
        /** Delay compensation stops at this many samples per feed (about 2 s at 96 kHz). */
        static constexpr int maxCompensation = 1 << 18;
        /** Track delay lines are sized for their longest delay at this sample rate. */
        static constexpr double maxDelayRate = 192000.0;

        ProjectPlayer();
        ~ProjectPlayer();

        void prepare (double sampleRate, int maximumBlockSize);
        void release();

        /** Compiles and publishes the project. Cheap for edits: only new instruments,
            inserts or audio files cost anything. */
        void setProject (const model::Project& project);

        // Transport
        /** Starts playing. Starting from a stop also restarts the master loudness reading, so each
            playback is a fresh measurement. */
        void play() noexcept
        {
            if (! playing.load())
                loudness.requestReset();
            chasePending.store (true);
            looperRestart.store (true);
            epochCounter.fetch_add (1, std::memory_order_relaxed);
            playing.store (true);
        }
        /** Starts playing after `beats` of metronome clicks (a count-in). The playhead waits
            at its position until the count-in ends; captured MIDI keeps its true position, so
            notes played during the count-in land before the playhead. */
        void playWithCountIn (double beats) noexcept;
        /** Beats of count-in still to go (0 when none is running). */
        [[nodiscard]] double countInBeatsLeft() const noexcept { return countIn.load (std::memory_order_relaxed); }
        void stop() noexcept;
        /** MIDI panic: on the next block every instrument gets sustain off, all sound off,
            all notes off and pitch bend centre (plugins on all 16 channels). The transport
            keeps running. */
        void panic() noexcept { pendingPanic.store (true); }
        void setPlayheadBeat (double beat) noexcept;
        [[nodiscard]] double playheadBeat() const noexcept { return playhead.load (std::memory_order_relaxed); }
        [[nodiscard]] bool isPlaying() const noexcept      { return playing.load (std::memory_order_relaxed); }
        [[nodiscard]] double currentBpm() const noexcept   { return activeBpm.load (std::memory_order_relaxed); }
        [[nodiscard]] std::uint64_t transportEpoch() const noexcept { return epochCounter.load (std::memory_order_relaxed); }
        void setMetronome (bool on) noexcept               { metronomeOn.store (on); }
        [[nodiscard]] bool metronome() const noexcept      { return metronomeOn.load(); }
        /** How audio clips are read between samples (Setup > Audio). Any thread. */
        void setResampling (dsp::Resampling r) noexcept    { resamplingQuality.store (r); }
        [[nodiscard]] dsp::Resampling resampling() const noexcept { return resamplingQuality.load(); }

        /** Plays a note on one instrument immediately (step and piano roll previews). */
        void previewNote (model::Id instrument, int key, float velocity, bool isNoteOn) noexcept;

        /** Browser preview (ADR-0066): plays a decoded file straight to the main output pair,
            after the master and its meters, so auditioning never changes the mix, the loudness
            reading or a recording. Replaces a preview that is playing. `maxSeconds` <= 0 plays
            the whole file; otherwise it stops there with a 10 ms fade. Message thread. */
        void previewAudio (std::shared_ptr<const AudioAsset> asset, double maxSeconds, float gain = 0.7f);
        void stopPreviewAudio();
        /** True while a preview is sounding. */
        [[nodiscard]] bool isPreviewingAudio() const noexcept { return previewSounding.load (std::memory_order_relaxed); }

        /** MIDI from hardware inputs is played on this instrument. */
        void setLiveInstrument (model::Id instrument) noexcept { liveInstrument.store (instrument); }

        /** One live MIDI message captured while recording, at its song position. */
        struct CapturedMidi
        {
            double beat = 0.0;
            std::uint8_t data[3] {};
            std::uint32_t pass = 0;   ///< loop passes completed since capture was turned on
        };

        /** While on and playing, live MIDI (devices and the computer keyboard) is captured
            with its song position. Message thread. Turning it on clears old captures. */
        void setMidiCapture (bool on) noexcept;
        [[nodiscard]] bool midiCapture() const noexcept { return capturing.load(); }
        /** How many times playback jumped from the loop end back to its start since
            resetLoopCount() (or since capture was turned on). */
        [[nodiscard]] std::uint32_t loopCount() const noexcept { return loopWraps.load(); }
        void resetLoopCount() noexcept { loopWraps.store (0); }
        /** Message thread: moves everything captured so far into `out` (appends). */
        void takeCapturedMidi (std::vector<CapturedMidi>& out);

        /** Step recording (ADR-0035): while on, every live note-on (devices and musical
            typing) is kept, playing or not. Message thread; turning it on clears old ones. */
        struct TappedNote
        {
            std::uint8_t key = 0, velocity = 0;
        };
        void setNoteTap (bool on) noexcept;

        /** The always-on score log (ADR-0072): every live note-on and note-off (devices and the
            computer keyboard), playing or not, with the instrument it played and the number of
            samples processed before it. Message thread drains it; dropped when the FIFO is full. */
        struct LoggedMidi
        {
            std::uint64_t sample = 0;
            model::Id instrument = model::invalidId;
            std::uint8_t data[3] {};
        };
        void takeLoggedMidi (std::vector<LoggedMidi>& out);
        /** Samples processed since the player was made (the score log's clock). Any thread. */
        [[nodiscard]] std::uint64_t samplesProcessed() const noexcept { return samplesDone.load (std::memory_order_relaxed); }
        [[nodiscard]] bool noteTap() const noexcept { return tapping.load(); }
        /** Message thread: moves the tapped note-ons into `out` (appends). */
        void takeTappedNotes (std::vector<TappedNote>& out);

        /** Delay compensation (ADR-0069), as of the last setProject(): the latency of a channel's
            own running effects, and of the whole path from the sources to the master's output.
            Message thread. Offline renders skip the master latency so their audio lines up. */
        [[nodiscard]] int channelLatencySamples (int channel) const noexcept;
        [[nodiscard]] int outputLatencySamples() const noexcept { return masterLatency; }
        /** The rate prepare() was given (0 before the first prepare). */
        [[nodiscard]] double sampleRateInUse() const noexcept { return sampleRate; }

        /** Returns and resets the held peak of one mixer channel (0 = master). */
        [[nodiscard]] LevelReading takeChannelPeak (int channel) noexcept;
        /** Non-destructive decaying peak of one mixer channel (0 = master). Any number of UI
            views can poll this concurrently without stealing readings from each other. */
        [[nodiscard]] LevelReading readChannelPeak (int channel) const noexcept;
        /** Count of full playback snapshot rebuilds via setProject() (profiling & regression tests). */
        [[nodiscard]] std::uint64_t snapshotBuildCount() const noexcept { return snapshotBuildCounter.load (std::memory_order_relaxed); }
        /** Message thread: true when the active snapshot already has an audible/automated send slot
            from `fromChannel` to `toChannel`, so live level updates can bypass setProject(). */
        [[nodiscard]] bool hasActiveSend (int fromChannel, int toChannel) const noexcept;
        /** Lock-free live send level update for an already-active send (0..model::Send::maxLevel).
            Clears automatically on the next setProject(). Preserves polarity inversion, smoothing,
            pre/post tap, PDC delay, and automation priority. */
        void setLiveSendLevel (int fromChannel, int toChannel, float level) noexcept;

        /** Audio thread: exact DAW timeline spans recorded during the most recent process() call
            (including tempo map segments and intra-block loop wraps) for monitor-only Mr Translate. */
        [[nodiscard]] const dsp::TranslateBlockSpan* lastBlockSpans() const noexcept { return translateSpans.data(); }
        [[nodiscard]] int lastBlockSpanCount() const noexcept { return translateSpanCount; }
        /** Audio thread: bitmask of hardware output pairs (bit k = Out (2k+1)-(2k+2)) currently used by
            channel direct-outs, so Mr Translate refuses colliding monitor pairs cleanly. */
        [[nodiscard]] std::uint32_t lastDirectOutPairMask() const noexcept { return translateDirectOutMask; }

        /** Live spectrum (ADR-0080): the audio thread keeps the latest mono samples (left plus right,
            halved, after the fader) of one mixer channel, -1 for none. readSpectrum copies the latest
            `count` of them, oldest first, and returns how many it copied. Any thread, lock-free. */
        void setSpectrumChannel (int channel) noexcept { spectrumChannel.store (channel, std::memory_order_relaxed); }
        [[nodiscard]] int spectrumChannelInUse() const noexcept { return spectrumChannel.load (std::memory_order_relaxed); }
        int readSpectrum (float* dest, int count) const noexcept;
        /** Read-only pre-FX mono tap of the same channel for single-cycle before/after scope (ADR-0162). */
        int readPreSpectrum (float* dest, int count) const noexcept;
        static constexpr int spectrumCapacity = 8192;

        /** The audio logger (ADR-0084): what the master played, kept in memory. Give it a capacity
            to turn it on (the app does, from its settings; renders leave it off). It logs
            whether or not the transport runs, before or after the master's effects and fader. */
        [[nodiscard]] dsp::AudioLog& audioLog() noexcept { return audioLogBuffer; }
        void setAudioLogBeforeEffects (bool before) noexcept { audioLogBefore.store (before, std::memory_order_relaxed); }
        [[nodiscard]] bool audioLogBeforeEffects() const noexcept { return audioLogBefore.load (std::memory_order_relaxed); }

        /** Loads (or returns the cached) audio file. nullptr if unreadable. */
        [[nodiscard]] std::shared_ptr<const AudioAsset> loadAudio (const std::string& utf8Path);

        /** Bytes of decoded audio the current song holds in memory (clips, stems, pads, samples);
            updated by setProject. Every file is held whole, decoded to 32-bit float (audit M1). */
        [[nodiscard]] std::int64_t audioMemoryBytes() const noexcept { return audioBytes.load (std::memory_order_relaxed); }
        /** Bytes of decoded audio the current song plays from disk (files longer than the
            streaming threshold, ADR-0120). The system keeps only the parts in use in memory. */
        [[nodiscard]] std::int64_t audioStreamedBytes() const noexcept { return streamedTotal.load (std::memory_order_relaxed); }
        /** Files longer than this play from disk; shorter ones are held in memory. 30 s by default.
            Message thread; applies to files loaded after the call. */
        void setStreamingThresholdSeconds (double seconds) noexcept { streamAfterSeconds = seconds; }
        /** Where decoded files go; the shared temp cache when not set. Message thread (tests). */
        void setStreamingCacheFolder (const juce::File& folder) { streamFolder = folder; }

        /** The hosted plugin behind an instrument or insert, for opening its editor. */
        [[nodiscard]] HostedPlugin* instrumentPlugin (model::Id instrument) const;
        [[nodiscard]] HostedPlugin* effectPlugin (model::Id effect) const;
        /** Native Mr Instrument live state update & opt-in telemetry (zero cost when closed, ADR-0207). */
        void setMrInstrumentTelemetryEnabled (model::Id instrument, bool enabled);
        [[nodiscard]] dsp::mrinstruments::Telemetry mrInstrumentTelemetry (model::Id instrument) const;
        void updateMrInstrumentLive (model::Id instrument, const model::instruments::MrInstrumentState& state);
        /** Mr Drummer (ADR-0226): the sound of a layer (the user's file or a built-in drum), or null. */
        [[nodiscard]] std::shared_ptr<const AudioAsset> drummerSound (const model::drummer::Layer& layer, std::string& error);
        /** Mr Drummer: a kit being edited, heard at once. Ringing drums carry on. */
        void updateDrummerLive (model::Id instrument, const model::drummer::Kit& kit);
        [[nodiscard]] DrummerHits drummerHits (model::Id instrument) const;
        /** True when the insert's plugin turned out to be an instrument at the last
            setProject(): mixer effect slots run effects only, so it is not played. */
        [[nodiscard]] bool isInstrumentInEffectSlot (model::Id effect) const;
        /** The index of a plugin parameter named by an automation lane's param ("plugin:<id>"),
            or -1. Message thread. */
        [[nodiscard]] static int pluginParameterIndex (HostedPlugin&, const std::string& laneParam);
        /** Output pairs the audio device had at the last block (1 = only the main pair). */
        [[nodiscard]] int deviceOutputPairs() const noexcept { return std::max (1, deviceOutputs.load (std::memory_order_relaxed) / 2); }
        /** The prefix of automation lane params that name a plugin parameter. */
        static constexpr const char* pluginParamPrefix = "plugin:";

        /** The running built-in effect for a song effect id (for gain-reduction meters). */
        [[nodiscard]] const dsp::Effect* builtInEffect (model::Id effect) const;

        /** Master loudness (EBU R 128 momentary, short-term, integrated, true peak). */
        [[nodiscard]] dsp::LoudnessReading loudnessReading() const noexcept { return loudness.reading(); }
        void resetLoudness() noexcept { loudness.requestReset(); }

        /** While a lane is being written (Touch, Latch, Write), its control plays the live
            fader or knob value instead of the curve. Up to `maxOverrides` lanes at once. */
        static constexpr int maxOverrides = 16;
        void setAutomationOverride (model::Id laneId, bool overridden) noexcept;
        [[nodiscard]] bool isAutomationOverridden (model::Id laneId) const noexcept;

        /** Copies every loaded plugin's current state into the song (base64), so saving
            keeps each plugin's sound and settings. Returns how many states changed.
            A plugin's stored state is applied only when the plugin is loaded. */
        int capturePluginStates (model::Project& project);

        /** Drops every cached instrument and insert, so the next setProject() loads
            them fresh (with their stored state). Use when a different song is opened. */
        void forgetRuntimes();

        /** Every hosted plugin currently owned by the song (instruments and inserts). */
        [[nodiscard]] std::vector<HostedPlugin*> plugins() const;

        /** Load errors from the last setProject(), for the UI (instrument or insert). */
        [[nodiscard]] std::vector<std::string> problems() const;

        /** Third-party plugin slots skipped by policy (disabled, quarantined, or Safe Recovery)
            at the last setProject(). Message thread. */
        [[nodiscard]] std::vector<std::string> skippedPlugins() const;

        /** Sets the third-party plugin load policy enforced by setProject() (disabled, quarantined,
            Safe Song Recovery, and optional durable load-marker callbacks). Message thread. */
        void setPluginLoadPolicy (PluginLoadPolicy policy);

        /** Transient non-destructive audition override for Mr Vocal PitchTune Note Editor
            (Original / Edited / Edited + Live, ADR-0150). Never mutates saved project state
            and never affects offline export/freeze. Message thread. */
        struct PitchTuneAudition
        {
            model::Id clipId = model::invalidId;          ///< audio clip whose file is transiently overridden
            std::string fileOverride;                      ///< UTF-8 path; empty = use clip's audioFile
            model::Id bypassEffectId = model::invalidId;   ///< Live PitchTune insert transiently bypassed
            model::Id enableEffectId = model::invalidId;   ///< Live PitchTune insert transiently forced active
            bool operator== (const PitchTuneAudition&) const = default;
            [[nodiscard]] bool active() const noexcept
            {
                return clipId != model::invalidId || bypassEffectId != model::invalidId || enableEffectId != model::invalidId;
            }
        };
        void setPitchTuneAudition (PitchTuneAudition audition);
        void clearPitchTuneAudition();
        [[nodiscard]] PitchTuneAudition pitchTuneAudition() const;

        /** Transient non-destructive preview override for F01 Mr Vocal Rider (ADR-0152).
            Plays an analyzed offline rideGain envelope in Written Curve mode without mutating
            project state, and clears automatically on cancel, editor close, or song reload. */
        struct VocalRiderPreview
        {
            model::Id effectId = model::invalidId;
            int channel = -1;
            std::vector<model::AutomationPoint> points;
            bool operator== (const VocalRiderPreview&) const = default;
            [[nodiscard]] bool active() const noexcept
            {
                return effectId != model::invalidId && channel >= 0 && ! points.empty();
            }
        };
        void setVocalRiderPreview (VocalRiderPreview preview);
        void clearVocalRiderPreview();
        [[nodiscard]] VocalRiderPreview vocalRiderPreview() const;

        /** Frees snapshots the audio thread no longer uses. Call from a UI timer. */
        void collectGarbage();

        /** Message thread. True when a plugin reported a new latency, or a built-in effect's
            latency moved (Linear phase, Oversample) since the song was last set: set the song
            again to redo delay compensation (audit H5). */
        [[nodiscard]] bool latencyChanged();

        // Looper (ADR-0023). Pads play in time with a looper clock that starts with the
        // transport and runs on through arrangement loops and seeks.

        enum class PadState : int { stopped, queuedPlay, playing, queuedStop };
        enum class LoopRecordPhase : int { none, armed, recording, tail, done, cancelled };

        /** Starts a pad at the next launch boundary (bar, beat or at once), from its loop start.
            A pad waiting to stop keeps playing instead. */
        void looperLaunch (int pad) noexcept;
        /** Stops a pad at the next launch boundary (a pad waiting to start is cancelled). */
        void looperStop (int pad) noexcept;
        void looperStopAll() noexcept;
        [[nodiscard]] PadState looperPadState (int pad) const noexcept;
        /** Position inside the loop, 0..1 (0 when stopped). */
        [[nodiscard]] float looperPadProgress (int pad) const noexcept;

        /** Arms a recording into `pad` of `lengthBeats`. A new recording starts on the next bar;
            an overdub (overdubBase set: the pad's current audio) waits for the pad's next loop
            start and layers the input onto it. The input is read `latencySamples` late to undo
            the round trip. At the loop end the pad plays the new audio at once. Message thread.
            False when a recording is already in progress or the length is invalid. */
        bool looperRecord (int pad, double lengthBeats, int latencySamples,
                           std::shared_ptr<const AudioAsset> overdubBase = nullptr);

        /** How a new (not overdub) recording starts. ADR-0037. */
        struct LoopRecordStart
        {
            bool atOnce = false;        ///< start on the next block, not the next bar (a free first loop)
            double countInBeats = 0.0;  ///< wait at least this long on the looper clock before the bar it starts on
        };
        /** A recording of open length (lengthBeats <= 0) runs until looperCloseRecording(), or 32 bars. */
        bool looperRecord (int pad, double lengthBeats, int latencySamples, LoopRecordStart);
        /** Ends an open recording: at once when it started at once, else on the next bar. */
        void looperCloseRecording() noexcept;
        /** True for an open-length recording that has not been given its length yet. */
        [[nodiscard]] bool looperRecordIsOpen() const noexcept;
        /** The looper beat a finished recording started on (where its first pass lies). */
        [[nodiscard]] double looperRecordStartBeat() const noexcept;

        /** A pad started or stopped sounding, on the looper clock (see model::looper::PadEvent). */
        struct LooperEvent
        {
            int pad = 0;
            bool started = false;
            double beat = 0.0;
            double anchorBeat = 0.0;
        };
        /** Moves the pad events since the last call into `out`. Message thread. */
        void takeLooperEvents (std::vector<LooperEvent>& out);
        /** The looper clock (a straight timeline from where the transport started). */
        [[nodiscard]] double looperClockBeat() const noexcept { return looperClock.load (std::memory_order_relaxed); }
        /** Times internal insert/output sanitization caught a non-finite or > +24 dBFS runaway
            signal episode (ADR-0121, ADR-0122). Any thread. */
        [[nodiscard]] std::uint32_t outputFaults() const noexcept { return guardFaults.load (std::memory_order_relaxed); }

        /** The next tempo change keeps playing pads at their place in time rather than in
            beats (a free first loop sets the tempo while it plays). */
        void looperKeepTimeOnTempoChange() noexcept { keepTimeOnTempo.store (true); }
        /** Peak level of the audio input since the last call, 0..1+. */
        [[nodiscard]] float takeLooperInputLevel() noexcept { return inputLevel.exchange (0.0f); }

        /** A tap this soon after a launch point still counts for it (the pad starts in phase). */
        static constexpr double lateTapGraceSeconds = 0.08;
        /** Cancels an armed or running recording (a finished one is kept). */
        void looperCancelRecording() noexcept;
        [[nodiscard]] LoopRecordPhase looperRecordPhase() const noexcept;
        [[nodiscard]] int looperRecordPad() const noexcept;
        [[nodiscard]] bool looperRecordIsOverdub() const noexcept;
        /** 0..1 through the recording (0 while armed). */
        [[nodiscard]] float looperRecordProgress() const noexcept;
        /** When the phase is done: copies the finished loop (latency removed). The pad keeps
            playing it from the recording until looperReleaseRecording(). Message thread. */
        bool copyFinishedLoop (int& pad, double& lengthBeats, juce::AudioBuffer<float>& out, double& rate) const;
        /** Forgets a finished or cancelled recording. Call after setProject() holds the saved
            loop, so playback moves over without a gap. Message thread. */
        void looperReleaseRecording();

        /** Audio thread. Adds the song into outputs. liveMidi goes to the live instrument.
            `inputs` (the audio input) is played through the mixer channels of tracks that
            monitor their input. */
        void process (float* const* outputs, int numOutputs, int numSamples, const juce::MidiBuffer& liveMidi,
                      const float* const* inputs = nullptr, int numInputs = 0) noexcept;

    private:
        struct InstrumentRuntime;
        struct EffectRuntime;
        struct Snapshot;

        struct PeakHold
        {
            std::atomic<float> left { 0.0f }, right { 0.0f };
        };

        struct PreviewEvent
        {
            model::Id instrument = model::invalidId;
            std::uint8_t data[3] {};
        };

        struct AudioPreview
        {
            std::shared_ptr<const AudioAsset> asset;
            double endFrame = 0.0;   ///< in the asset's frames
            float gain = 0.7f;
        };
        void renderPreview (float* const* outputs, int numOutputs, int numSamples) noexcept;
        void retirePreviewLocked();

        struct ClipRamp
        {
            int start = 0;
            int total = 0;
            bool fadeOut = false;
        };
        struct LoopCrossfade
        {
            int remaining = 0;
            int total = 0;
            double tailBeat = 0.0;
            double tailBps = 0.0;
        };
        void renderChunk (Snapshot&, float* const* outputs, int numOutputs, int offset, int numSamples, const juce::MidiBuffer* liveMidi,
                          int blockSamples) noexcept;
        void scheduleSegment (Snapshot&, double fromBeat, double toBeat, int sampleOffset, double beatsPerSample) noexcept;
        void renderAudioClips (Snapshot&, double fromBeat, int sampleOffset, int numSamples, double beatsPerSample,
                               ClipRamp ramp) noexcept;
        void renderMetronome (double fromBeat, double toBeat, int sampleOffset, double beatsPerSample, double beatsPerBar,
                              bool force = false) noexcept;
        void releaseHeldNotes (Snapshot&) noexcept;
        void renderLooper (Snapshot&, double fromBeat, int sampleOffset, int numSamples, double beatsPerSample, int inputOffset) noexcept;
        void renderPads (Snapshot&, double fromBeat, int sampleOffset, int numSamples, double beatsPerSample) noexcept;
        void applyLaunches (Snapshot&, double beat) noexcept;
        void startPad (Snapshot&, size_t pad, double anchor, double beat) noexcept;
        void stopPad (size_t pad, double beat) noexcept;
        void pushLooperEvent (int pad, bool started, double beat, double anchor) noexcept;
        /** Sends every controller lane the value in force at `beat` (or its default), so
            playback from anywhere sounds as it does when played from the start. */
        void chaseControllers (Snapshot&, double beat, int sampleOffset, bool defaultsOnly = false) noexcept;
        void prepareRuntimesLocked();

        // Message-thread state, guarded by runtimeMutex (never taken on the audio thread).
        mutable std::mutex runtimeMutex;
        std::map<model::Id, std::shared_ptr<InstrumentRuntime>> instrumentCache;
        std::map<model::Id, std::shared_ptr<EffectRuntime>> effectCache;
        std::vector<std::pair<const EffectRuntime*, int>> latencyBasis;   // built-in latencies at the last setProject()
        /** Inserts whose plugin is an instrument, by effect id, with the path that was
            checked: not played, and not loaded again while the path stays the same. */
        std::map<model::Id, std::string> instrumentInserts;
        std::map<std::string, std::shared_ptr<const AudioAsset>> audioCache;
        /** Delay lines that outlive snapshots (track delay, compensation of outputs and sends),
            keyed by {channel, kind, target}, so an edit never empties a line that is sounding. */
        std::map<std::array<int, 3>, std::shared_ptr<dsp::StereoDelay>> delayCache;
        std::array<int, numChannels> latencyReport {};
        int masterLatency = 0;
        std::vector<std::string> loadProblems;
        std::vector<std::string> skippedPluginList;
        PluginLoadPolicy pluginLoadPolicy;
        PitchTuneAudition pitchAudition;
        VocalRiderPreview riderPreview;
        juce::AudioFormatManager formats;

        std::unique_ptr<Snapshot> owned;                                // the published snapshot
        std::vector<std::pair<std::unique_ptr<Snapshot>, std::uint64_t>> retired;
        std::atomic<Snapshot*> current { nullptr };
        std::atomic<std::uint64_t> blocksDone { 0 };

        double sampleRate = 0.0;
        int blockSize = 0;

        // Transport (atomics shared with the audio thread)
        std::atomic<bool> playing { false };
        std::atomic<bool> metronomeOn { false };
        std::atomic<dsp::Resampling> resamplingQuality { dsp::Resampling::cubic };
        std::atomic<double> countIn { 0.0 };
        std::atomic<double> playhead { 0.0 };
        std::atomic<double> pendingSeek { -1.0 };
        std::atomic<bool> pendingStopRelease { false };
        std::atomic<bool> pendingPanic { false };
        std::atomic<bool> chasePending { false };
        std::atomic<model::Id> liveInstrument { model::invalidId };

        // Preview notes: many producers (spin lock), one wait-free consumer.
        static constexpr int previewCapacity = 512;
        static constexpr int captureCapacity = 8192;
        std::atomic<bool> capturing { false };
        std::atomic<std::uint32_t> loopWraps { 0 };
        juce::AbstractFifo captureFifo { captureCapacity };
        std::vector<CapturedMidi> captured = std::vector<CapturedMidi> (captureCapacity);   // heap: keeps the player small enough for a stack (Windows has 1 MB)
        static constexpr int logCapacity = 4096;
        juce::AbstractFifo logFifo { logCapacity };
        std::vector<LoggedMidi> logged = std::vector<LoggedMidi> (logCapacity);   // heap: keeps the player small enough for a stack (Windows has 1 MB)
        std::atomic<std::uint64_t> samplesDone { 0 };
        std::atomic<std::uint32_t> guardFaults { 0 };
        bool blockFaulted = false, inFaultEpisode = false;   // audio thread
        std::atomic<std::int64_t> audioBytes { 0 }, streamedTotal { 0 };
        double streamAfterSeconds = 30.0;   // message thread
        juce::File streamFolder;            // message thread; empty: disk::cacheFolder()

        /** Read-ahead for audio played from disk (ADR-0120): a background thread touches the pages
            the next few seconds of each streamed clip need, so the audio thread does not wait on
            the disk. It keeps its own copy of what it needs, never the snapshot. */
        struct PrefetchClip
        {
            std::shared_ptr<const AudioAsset> asset;
            double startSeconds = 0.0, endSeconds = 0.0, offsetSeconds = 0.0;
            bool loop = false;
        };
        struct PrefetchPlan
        {
            std::vector<PrefetchClip> clips;
            double bpm = 120.0;
            std::vector<model::TempoPoint> tempo;
        };
        class Prefetcher;
        std::mutex prefetchMutex;
        PrefetchPlan prefetchPlan;   // guarded by prefetchMutex
        std::unique_ptr<Prefetcher> prefetcher;
        void prefetchOnce();
        static constexpr int tapCapacity = 256;
        std::atomic<bool> tapping { false };
        juce::AbstractFifo tapFifo { tapCapacity };
        std::array<TappedNote, tapCapacity> tapped {};

        juce::AbstractFifo previewFifo { previewCapacity };
        std::array<PreviewEvent, previewCapacity> previewEvents {};
        juce::SpinLock previewLock;

        // Audio-thread working memory (allocated in prepare)
        std::array<juce::AudioBuffer<float>, numChannels> buses;
        std::array<juce::AudioBuffer<float>, numChannels> taps;   // post-effects, pre-fader copies
        std::array<dsp::ChannelEq, numChannels> channelEqs;         // each channel's own EQ (ADR-0069)
        juce::AudioBuffer<float> sendScratch;                       // a send's copy while it is delayed
        juce::AudioBuffer<float> sidechainScratch;                  // a sidechain tap's copy while it is delayed (ADR-0126)
        juce::AudioBuffer<float> bypassScratch;                     // dry copy during bypass crossfades & pre-fader mute ramps (ADR-0126)
        juce::AudioBuffer<float> clipFxScratch;                     // per-item clip FX chain buffer (P2-2, ADR-0176)
        dsp::LoudnessMeter loudness;
        std::atomic<int> deviceOutputs { 2 };
        std::array<std::atomic<model::Id>, maxOverrides> automationOverrides {};
        std::array<PeakHold, numChannels> peaks;
        std::array<PeakHold, numChannels> livePeaks;
        std::array<bool, numChannels> processedChannelThisChunk {};
        std::atomic<std::uint64_t> snapshotBuildCounter { 0 };
        static constexpr size_t liveSendTableSize = static_cast<size_t> (numChannels) * static_cast<size_t> (numChannels);
        std::unique_ptr<std::array<std::atomic<float>, liveSendTableSize>> liveSendGain;
        std::atomic<bool> liveSendDirty { false };
        std::atomic<int> spectrumChannel { -1 };
        dsp::AudioLog audioLogBuffer;
        std::atomic<bool> audioLogBefore { false };
        std::atomic<double> activeBpm { 120.0 };
        std::atomic<std::uint64_t> epochCounter { 1 };
        std::array<std::atomic<float>, spectrumCapacity> spectrumRing {};
        std::atomic<std::uint64_t> spectrumWritten { 0 };
        std::unique_ptr<std::array<std::atomic<float>, spectrumCapacity>> spectrumPreRing {
            std::make_unique<std::array<std::atomic<float>, spectrumCapacity>>()
        };
        std::atomic<std::uint64_t> spectrumPreWritten { 0 };
        std::array<float, numChannels> smoothedL {}, smoothedR {};
        std::array<float, numChannels> smoothedPreFader {};         // click-free mute ramp for pre-fader sends (ADR-0126)
        std::vector<float> smoothedSendLevel;                       // per (src, dst) smoothed send level (ADR-0181)
        std::vector<std::uint8_t> sendGainPrimed;                   // false until first block after prepare() (ADR-0181)
        /** False until a channel's fader gain has been applied once after prepare(): the first
            block starts at the fader's value instead of fading in from silence, so an offline
            render (export, freeze, bounce) keeps the attack at the start of its range. */
        std::array<bool, numChannels> gainPrimed {};
        LoopCrossfade loopXfade {};                                 // audio thread: transport loop-wrap crossfade (ADR-0126)
        std::uint64_t lastEventsHash = 0;      // audio thread: the schedule hash of the last block played
        bool haveLastEventsHash = false;
        HostTransport blockTransport;            // audio thread: the song position plugins see this chunk
        std::array<dsp::TranslateBlockSpan, dsp::translateMaxBlockSpans> translateSpans {};
        int translateSpanCount = 0;
        std::uint32_t translateDirectOutMask = 0;
        void recordTranslateSpan (int sampleOffset, int numSamples, double startSeconds, bool isPlaying) noexcept;
        const float* const* blockInputs = nullptr;   // the current process() call's audio input
        int blockNumInputs = 0;
        double clickPhase = 0.0, clickEnv = 0.0, clickFreq = 1000.0;

        // Browser preview: published like snapshots, retired once the audio thread moved on.
        std::unique_ptr<AudioPreview> ownedPreview;                    // message thread, under runtimeMutex
        std::vector<std::pair<std::unique_ptr<AudioPreview>, std::uint64_t>> retiredPreviews;
        std::atomic<AudioPreview*> preview { nullptr };
        std::atomic<bool> previewSounding { false };
        AudioPreview* previewSeen = nullptr;                           // audio thread
        double previewPos = 0.0;                                       // audio thread, asset frames

        // Looper
        struct LoopRecording;
        static constexpr int numPads = model::Looper::numPads;
        std::array<std::atomic<int>, numPads> padStates {};
        std::array<std::atomic<float>, numPads> padProgress {};
        std::array<double, numPads> padAnchor {};          // audio thread: beat the pad's loop started on
        std::atomic<LoopRecording*> loopRecording { nullptr };
        std::unique_ptr<LoopRecording> ownedRecording;     // message thread
        std::vector<std::pair<std::unique_ptr<LoopRecording>, std::uint64_t>> retiredRecordings;
        double looperBeat = 0.0;                           // audio thread: the looper clock
        bool looperRunning = false;
        std::atomic<bool> looperRestart { false };        // play() restarts the looper clock
        LoopRecordStart nextRecordStart {};                // message thread: for the fixed-length overload
        double lastLaunchBeat = -1.0e300;                  // audio thread: the last launch point applied
        double lastLooperBpm = 0.0;                        // audio thread
        std::atomic<double> looperClock { 0.0 };
        std::atomic<bool> keepTimeOnTempo { false };
        std::atomic<float> inputLevel { 0.0f };
        static constexpr int looperEventCapacity = 1024;
        juce::AbstractFifo looperEventFifo { looperEventCapacity };
        std::vector<LooperEvent> looperEvents = std::vector<LooperEvent> (looperEventCapacity);   // heap: keeps the player small on the stack
    };
}
