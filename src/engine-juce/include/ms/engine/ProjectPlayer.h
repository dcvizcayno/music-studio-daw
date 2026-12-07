#pragma once

#include <ms/engine/AudioEngine.h>
#include <ms/engine/HostedPlugin.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/Loudness.h>
#include <ms/model/Project.h>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ms::engine
{
    /** A decoded audio file held in memory, plus a min/max overview for waveform drawing. */
    struct AudioAsset
    {
        static constexpr int framesPerPeak = 256;

        juce::AudioBuffer<float> buffer;   ///< 1 or 2 channels
        double sampleRate = 44100.0;
        std::vector<float> peaks;          ///< pairs of (min, max) per framesPerPeak, mono mix

        [[nodiscard]] double lengthSeconds() const noexcept
        {
            return sampleRate > 0.0 ? buffer.getNumSamples() / sampleRate : 0.0;
        }
    };

    /** Plays a model::Project: pattern clips through instruments, audio clips from
        memory, a 16-channel mixer with effects, sends, buses and sidechain keys,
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

        ProjectPlayer();
        ~ProjectPlayer();

        void prepare (double sampleRate, int maximumBlockSize);
        void release();

        /** Compiles and publishes the project. Cheap for edits: only new instruments,
            inserts or audio files cost anything. */
        void setProject (const model::Project& project);

        // Transport
        void play() noexcept               { chasePending.store (true); playing.store (true); }
        /** Starts playing after `beats` of metronome clicks (a count-in). The playhead waits
            at its position until the count-in ends; captured MIDI keeps its true position, so
            notes played during the count-in land before the playhead. */
        void playWithCountIn (double beats) noexcept;
        /** Beats of count-in still to go (0 when none is running). */
        [[nodiscard]] double countInBeatsLeft() const noexcept { return countIn.load (std::memory_order_relaxed); }
        void stop() noexcept;
        void setPlayheadBeat (double beat) noexcept;
        [[nodiscard]] double playheadBeat() const noexcept { return playhead.load (std::memory_order_relaxed); }
        [[nodiscard]] bool isPlaying() const noexcept      { return playing.load (std::memory_order_relaxed); }
        void setMetronome (bool on) noexcept               { metronomeOn.store (on); }
        [[nodiscard]] bool metronome() const noexcept      { return metronomeOn.load(); }

        /** Plays a note on one instrument immediately (step and piano roll previews). */
        void previewNote (model::Id instrument, int key, float velocity, bool isNoteOn) noexcept;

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

        /** Returns and resets the held peak of one mixer channel (0 = master). */
        [[nodiscard]] LevelReading takeChannelPeak (int channel) noexcept;

        /** Loads (or returns the cached) audio file. nullptr if unreadable. */
        [[nodiscard]] std::shared_ptr<const AudioAsset> loadAudio (const std::string& utf8Path);

        /** The hosted plugin behind an instrument or insert, for opening its editor. */
        [[nodiscard]] HostedPlugin* instrumentPlugin (model::Id instrument) const;
        [[nodiscard]] HostedPlugin* effectPlugin (model::Id effect) const;

        /** The running built-in effect for a song effect id (for gain-reduction meters). */
        [[nodiscard]] const dsp::Effect* builtInEffect (model::Id effect) const;

        /** Master loudness (EBU R 128 momentary, short-term, integrated, true peak). */
        [[nodiscard]] dsp::LoudnessReading loudnessReading() const noexcept { return loudness.reading(); }
        void resetLoudness() noexcept { loudness.requestReset(); }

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

        /** Frees snapshots the audio thread no longer uses. Call from a UI timer. */
        void collectGarbage();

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

        void renderChunk (Snapshot&, float* const* outputs, int numOutputs, int offset, int numSamples, const juce::MidiBuffer* liveMidi) noexcept;
        void scheduleSegment (Snapshot&, double fromBeat, double toBeat, int sampleOffset, double beatsPerSample) noexcept;
        void renderAudioClips (Snapshot&, double fromBeat, int sampleOffset, int numSamples, double beatsPerSample) noexcept;
        void renderMetronome (double fromBeat, double toBeat, int sampleOffset, double beatsPerSample, bool force = false) noexcept;
        void releaseHeldNotes (Snapshot&) noexcept;
        /** Sends every controller lane the value in force at `beat` (or its default), so
            playback from anywhere sounds as it does when played from the start. */
        void chaseControllers (Snapshot&, double beat, int sampleOffset, bool defaultsOnly = false) noexcept;
        void prepareRuntimesLocked();

        // Message-thread state, guarded by runtimeMutex (never taken on the audio thread).
        mutable std::mutex runtimeMutex;
        std::map<model::Id, std::shared_ptr<InstrumentRuntime>> instrumentCache;
        std::map<model::Id, std::shared_ptr<EffectRuntime>> effectCache;
        std::map<std::string, std::shared_ptr<const AudioAsset>> audioCache;
        std::vector<std::string> loadProblems;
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
        std::atomic<double> countIn { 0.0 };
        std::atomic<double> playhead { 0.0 };
        std::atomic<double> pendingSeek { -1.0 };
        std::atomic<bool> pendingStopRelease { false };
        std::atomic<bool> chasePending { false };
        std::atomic<model::Id> liveInstrument { model::invalidId };

        // Preview notes: many producers (spin lock), one wait-free consumer.
        static constexpr int previewCapacity = 512;
        static constexpr int captureCapacity = 8192;
        std::atomic<bool> capturing { false };
        std::atomic<std::uint32_t> loopWraps { 0 };
        juce::AbstractFifo captureFifo { captureCapacity };
        std::array<CapturedMidi, captureCapacity> captured {};

        juce::AbstractFifo previewFifo { previewCapacity };
        std::array<PreviewEvent, previewCapacity> previewEvents {};
        juce::SpinLock previewLock;

        // Audio-thread working memory (allocated in prepare)
        std::array<juce::AudioBuffer<float>, numChannels> buses;
        std::array<juce::AudioBuffer<float>, numChannels> taps;   // post-effects, pre-fader copies
        dsp::LoudnessMeter loudness;
        std::array<PeakHold, numChannels> peaks;
        std::array<float, numChannels> smoothedL {}, smoothedR {};
        Snapshot* lastSeen = nullptr;
        const float* const* blockInputs = nullptr;   // the current process() call's audio input
        int blockNumInputs = 0;
        double clickPhase = 0.0, clickEnv = 0.0, clickFreq = 1000.0;
    };
}
