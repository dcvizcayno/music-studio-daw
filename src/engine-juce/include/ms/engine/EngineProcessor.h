#pragma once

#include <ms/core/Result.h>
#include <ms/core/RoundTripDetector.h>
#include <ms/engine/AudioEngine.h>
#include <ms/engine/HostedPlugin.h>
#include <ms/engine/MidiInputQueue.h>
#include <ms/engine/ProjectPlayer.h>

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <filesystem>
#include <memory>

namespace ms::engine
{
    /** Device-independent audio processing for the Phase 0 engine.

        Separated from the device so the exact same code path can be driven by a real
        audio device or by tests that call process() directly (offline, deterministic).

        Threading:
        - process() runs on the audio thread and is real-time safe: no allocation, no
          blocking locks, no file I/O. Disk writes happen on the background thread via
          JUCE's ThreadedWriter FIFO; the recorder swap uses a try-lock so the audio
          thread never waits.
        - Every other method is for the message thread. */
    class EngineProcessor
    {
    public:
        /** @param diskThread    background thread used for recording (and read-ahead).
                                 Must be started by the owner.
            @param useReadAhead  false gives synchronous, deterministic file reads (tests). */
        EngineProcessor (juce::TimeSliceThread& diskThread, bool useReadAhead);
        ~EngineProcessor();

        void prepare (double sampleRate, int maximumBlockSize, int numInputChannels, int numOutputChannels);
        void release();
        [[nodiscard]] bool isPrepared() const noexcept { return preparedSampleRate > 0.0; }

        /** Audio thread. Output buffers are overwritten. */
        void process (const float* const* inputs, int numInputs,
                      float* const* outputs, int numOutputs,
                      int numSamples) noexcept;

        // Playback
        core::Result loadFile (const std::filesystem::path& file);
        void unloadFile();
        void play();
        void stop();
        void setPositionSeconds (double seconds);
        [[nodiscard]] double positionSeconds() const;
        [[nodiscard]] double lengthSeconds() const;
        [[nodiscard]] bool isPlaying() const;

        // Recording
        /** Records inputs firstInput .. firstInput + numChannels - 1 (numChannels 1 or 2, fewer
            if the device has fewer). */
        core::Result startRecording (const std::filesystem::path& file, int firstInput = 0, int numChannels = 2);
        void stopRecording();
        [[nodiscard]] bool isRecording() const noexcept { return recording.load (std::memory_order_acquire); }

        /** Song beat at the start of the first block written by the current or last
            recording (negative when it began during a count-in), or noRecordStart if nothing
            has been written yet. */
        [[nodiscard]] double recordingStartBeat() const noexcept { return recordStartBeat.load(); }
        /** recordingStartBeat() before anything was written. Real starts can be negative
            (a count-in from bar 1), so this is far below any song position. */
        static constexpr double noRecordStart = -1.0e9;

        /** The song player (arrangement, patterns, mixer). Its output is added after
            file playback. */
        [[nodiscard]] ProjectPlayer& projectPlayer() noexcept { return player; }

        // Monitoring, latency, meters
        void setInputMonitoring (bool on) noexcept { monitoring.store (on, std::memory_order_release); }
        [[nodiscard]] bool isInputMonitoring() const noexcept { return monitoring.load (std::memory_order_acquire); }

        void startRoundTripMeasurement();
        [[nodiscard]] RoundTripState roundTripState() const noexcept { return detector.state(); }
        [[nodiscard]] double lastRoundTripMilliseconds() const noexcept;

        // Instrument slot
        /** Prepares the plugin (if a device is open) and swaps it in without stopping
            audio. The previous instrument is released and destroyed on this thread after
            the audio thread has stopped using it. Pass nullptr to remove. */
        core::Result setInstrument (std::unique_ptr<HostedPlugin> plugin);
        [[nodiscard]] HostedPlugin* instrument() const noexcept { return ownedInstrument.get(); }

        /** Any non-audio thread. */
        bool queueMidi (const juce::MidiMessage& message) noexcept { return midiQueue.push (message); }

        [[nodiscard]] LevelReading takeInputPeak() noexcept;
        [[nodiscard]] LevelReading takeOutputPeak() noexcept;

    private:
        struct PeakHold
        {
            std::atomic<float> left { 0.0f }, right { 0.0f };
            void push (float l, float r) noexcept;
            LevelReading take() noexcept;
        };

        juce::TimeSliceThread& diskThread;
        const bool readAhead;

        juce::AudioFormatManager formatManager;
        juce::AudioTransportSource transport;
        std::unique_ptr<juce::AudioFormatReaderSource> readerSource;

        juce::SpinLock writerLock;
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;  // guarded by writerLock
        int writerChannels = 0;                                            // guarded by writerLock
        int writerFirst = 0;                                               // guarded by writerLock
        std::atomic<bool> recording { false };
        std::atomic<double> recordStartBeat { noRecordStart };
        ProjectPlayer player;

        std::atomic<bool> monitoring { false };
        core::RoundTripDetector detector;
        PeakHold inputPeaks, outputPeaks;

        /** False when the audio thread is still inside process() after the timeout (a stalled device). */
        [[nodiscard]] bool waitForAudioThreadToLeave() const noexcept;
        void renderInstrument (HostedPlugin&, float* const* outputs, int numOutputs, int numSamples) noexcept;

        std::unique_ptr<HostedPlugin> ownedInstrument;            // message thread
        /** Instruments swapped out while the audio thread never left process(): it may still be
            using them, so they are kept (not released) until a later wait succeeds (audit H9). */
        std::vector<std::unique_ptr<HostedPlugin>> strandedInstruments;   // message thread
        std::atomic<HostedPlugin*> activeInstrument { nullptr };  // read by the audio thread
        std::atomic<bool> insideProcess { false };
        MidiInputQueue midiQueue;
        juce::MidiBuffer midiBlock;                               // audio thread, preallocated
        juce::AudioBuffer<float> instrumentBuffer;                // audio thread, preallocated

        double preparedSampleRate = 0.0;
        int preparedInputs = 0;
        int preparedBlockSize = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EngineProcessor)
    };
}
