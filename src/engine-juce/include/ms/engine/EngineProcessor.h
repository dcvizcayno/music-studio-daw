#pragma once

#include <ms/core/Result.h>
#include <ms/core/RoundTripDetector.h>
#include <ms/dsp/ControlRoom.h>
#include <ms/dsp/InputHistoryLog.h>
#include <ms/dsp/OutputGuard.h>
#include <ms/engine/AudioEngine.h>
#include <ms/engine/HostedPlugin.h>
#include <ms/engine/MidiInputQueue.h>
#include <ms/engine/ProjectPlayer.h>

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <cstdint>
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
        /** @param diskThread  background thread the recorder writes to disk on. */
        explicit EngineProcessor (juce::TimeSliceThread& diskThread);
        ~EngineProcessor();

        void prepare (double sampleRate, int maximumBlockSize, int numInputChannels, int numOutputChannels);
        void release();
        [[nodiscard]] bool isPrepared() const noexcept { return preparedSampleRate > 0.0; }

        /** Audio thread. Output buffers are overwritten. */
        void process (const float* const* inputs, int numInputs,
                      float* const* outputs, int numOutputs,
                      int numSamples) noexcept;
        /** Audio thread (deterministic clock overload for sample-accurate MIDI timestamp tests). */
        void processWithBlockTime (const float* const* inputs, int numInputs,
                                   float* const* outputs, int numOutputs,
                                   int numSamples, double blockStartSeconds) noexcept;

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

        // Retrospective input history (P3-F01): independent physical input ring buffer (default OFF).
        void configureInputHistory (bool enabled, int firstInput, int numChannels, double durationSeconds);
        void clearInputHistory();
        [[nodiscard]] dsp::InputHistoryLog& inputHistory() noexcept { return inputHistoryBuffer; }
        [[nodiscard]] const dsp::InputHistoryLog& inputHistory() const noexcept { return inputHistoryBuffer; }
        [[nodiscard]] int inputHistoryFirstChannel() const noexcept { return inputHistoryFirst.load (std::memory_order_relaxed); }
        [[nodiscard]] int inputHistoryChannelCount() const noexcept { return inputHistoryChannels.load (std::memory_order_relaxed); }
        [[nodiscard]] int preparedInputChannels() const noexcept { return preparedInputs; }

        // Monitoring, latency, meters
        void setInputMonitoring (bool on) noexcept { monitoring.store (on, std::memory_order_release); }
        [[nodiscard]] bool isInputMonitoring() const noexcept { return monitoring.load (std::memory_order_acquire); }

        // Isolated Control Room / Monitor Bus (P2-1, ADR-0175): strictly live monitoring only;
        // never instantiated in offline export, stems, or track freeze.
        void setControlRoom (const dsp::ControlRoomState& state) noexcept { controlRoomBus.setState (state); }
        [[nodiscard]] dsp::ControlRoomState controlRoomState() const noexcept { return controlRoomBus.state(); }

        // Monitor-only Mr Translate (ADR-0200): strictly isolated inside ControlRoom on the live
        // speaker path; never affects Cue, direct-outs, recording, latency probe, export, or stems.
        void setTranslateState (const dsp::TranslateControlState& state) noexcept { translateMonitor.setControlState (state); }
        [[nodiscard]] dsp::TranslateControlState translateState() const noexcept { return translateMonitor.controlState(); }
        void disengageTranslate() noexcept { translateMonitor.disengage(); }
        void setTranslateReference (std::unique_ptr<dsp::TranslateReferenceBuffer> buffer);
        void collectTranslateGarbage();
        [[nodiscard]] dsp::TranslateTelemetry translateTelemetry() const noexcept { return translateMonitor.telemetry(); }
        int readTranslateAnalysisTap (dsp::TranslateMonitor::AnalysisTap& dst, int count) const
        {
            return translateMonitor.readAnalysisTap (dst, count);
        }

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

        /** Times the output guard silenced a broken signal (NaN, infinity or a runaway level)
            before it reached the speakers (ADR-0122). Includes internal ProjectPlayer insert/output
            fault catches (ADR-0121). Any thread. */
        [[nodiscard]] std::uint32_t outputGuardTrips() const noexcept { return guard.trips() + player.outputFaults(); }

        /** Buffers sent to the speakers that went over 0 dBFS and were clipped (ADR-0213). Any thread. */
        [[nodiscard]] std::uint32_t clippedBuffers() const noexcept { return guard.clippedBlocks(); }

    private:
        struct PeakHold
        {
            std::atomic<float> left { 0.0f }, right { 0.0f };
            void push (float l, float r) noexcept;
            LevelReading take() noexcept;
        };

        juce::TimeSliceThread& diskThread;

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
        dsp::ControlRoom controlRoomBus;         // audio thread; isolated live monitor bus before guard
        dsp::TranslateMonitor translateMonitor;  // audio thread; strictly monitor-only inside ControlRoom (ADR-0200)
        dsp::OutputGuard guard;                  // audio thread; last stage before the device
        std::unique_ptr<dsp::TranslateReferenceBuffer> ownedTranslateRef; // message thread
        std::vector<std::pair<std::unique_ptr<dsp::TranslateReferenceBuffer>, std::uint64_t>> retiredTranslateRefs; // message thread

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
        double lastBlockEndSeconds = 0.0;   ///< anchors live MIDI timestamps into intra-block sample offsets (P2-3)

        // Retrospective input history (P3-F01)
        dsp::InputHistoryLog inputHistoryBuffer;
        bool inputHistoryDesiredEnabled = false;
        double inputHistoryDesiredSeconds = 60.0;
        std::atomic<int> inputHistoryFirst { 0 };
        std::atomic<int> inputHistoryChannels { 1 };
        bool inputHistoryPrevPlaying = false;
        double inputHistoryPrevEndBeat = 0.0;
        std::uint64_t inputHistoryPrevEpoch = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EngineProcessor)
    };
}
