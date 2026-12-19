#include "ms/engine/EngineProcessor.h"

#include <ms/core/Paths.h>

#include <algorithm>
#include <cmath>
#include <thread>

namespace ms::engine
{
    namespace
    {
        constexpr int recorderFifoSamples = 1 << 16;  // about 1.4 s at 48 kHz of slack for disk stalls
        constexpr int recordingBitDepth = 24;
        constexpr int midiBlockBytes = 32768;   // audit L2

        float blockPeak (const float* data, int numSamples) noexcept
        {
            float peak = 0.0f;
            for (int i = 0; i < numSamples; ++i)
                peak = std::max (peak, std::fabs (data[i]));
            return peak;
        }

        void storeMax (std::atomic<float>& target, float value) noexcept
        {
            auto current = target.load (std::memory_order_relaxed);
            while (value > current && ! target.compare_exchange_weak (current, value, std::memory_order_relaxed))
            {
            }
        }

        juce::File toJuceFile (const std::filesystem::path& path)
        {
            return juce::File (juce::String::fromUTF8 (core::pathToUtf8 (path).c_str()));
        }
    }

    void EngineProcessor::PeakHold::push (float l, float r) noexcept
    {
        storeMax (left, l);
        storeMax (right, r);
    }

    LevelReading EngineProcessor::PeakHold::take() noexcept
    {
        return { left.exchange (0.0f, std::memory_order_relaxed), right.exchange (0.0f, std::memory_order_relaxed) };
    }

    EngineProcessor::EngineProcessor (juce::TimeSliceThread& thread)
        : diskThread (thread)
    {
    }

    EngineProcessor::~EngineProcessor()
    {
        [[maybe_unused]] auto ignored = setInstrument (nullptr);
        stopRecording();
        translateMonitor.disengage();
        (void) translateMonitor.swapReferenceBuffer (nullptr);
        (void) waitForAudioThreadToLeave();
        ownedTranslateRef.reset();
        retiredTranslateRefs.clear();
    }

    void EngineProcessor::prepare (double sampleRate, int maximumBlockSize, int numInputChannels, int /*numOutputChannels*/)
    {
        // A device change while recording would mix sample rates in one file.
        stopRecording();

        const double previousRate = preparedSampleRate;
        const int previousInputs = preparedInputs;

        preparedSampleRate = sampleRate;
        preparedBlockSize = maximumBlockSize;
        preparedInputs = numInputChannels;

        midiBlock.ensureSize (midiBlockBytes);
        instrumentBuffer.setSize (2, maximumBlockSize);
        controlRoomBus.prepare (sampleRate);
        translateMonitor.prepare (sampleRate, maximumBlockSize);
        guard.prepare (sampleRate);
        player.prepare (sampleRate, maximumBlockSize);

        // Retrospective input history (P3-F01): never silently re-enable; clear if topology changed,
        // otherwise keep existing pre-drop audio separated by a device-restart gap.
        if (inputHistoryDesiredEnabled)
        {
            const int first = inputHistoryFirst.load (std::memory_order_relaxed);
            const int ch = std::clamp (inputHistoryChannels.load (std::memory_order_relaxed), 1, 2);
            const bool canCapture = sampleRate > 0.0 && first >= 0 && first < numInputChannels;
            if (! canCapture)
            {
                inputHistoryBuffer.configure (false, 0.0, ch, 0.0);
            }
            else if (previousRate > 0.0 && std::abs (previousRate - sampleRate) < 1.0e-3
                     && previousInputs == numInputChannels && inputHistoryBuffer.isEnabled())
            {
                inputHistoryBuffer.markDeviceDiscontinuity (dsp::InputGapReason::deviceRestarted);
            }
            else
            {
                const int effectiveCh = (ch >= 2 && first + 1 < numInputChannels) ? 2 : 1;
                inputHistoryChannels.store (effectiveCh, std::memory_order_relaxed);
                inputHistoryBuffer.configure (true, sampleRate, effectiveCh, inputHistoryDesiredSeconds);
            }
            inputHistoryPrevPlaying = false;
            inputHistoryPrevEndBeat = 0.0;
            inputHistoryPrevEpoch = 0;
        }

        // No audio callback runs during prepare(), so the instrument can be re-prepared in place.
        if (ownedInstrument != nullptr)
        {
            std::string error;
            if (! ownedInstrument->prepare (sampleRate, maximumBlockSize, error))
            {
                activeInstrument.store (nullptr);
                juce::Logger::writeToLog ("Instrument could not be prepared: " + juce::String (error));
            }
            else
            {
                activeInstrument.store (ownedInstrument.get());
            }
        }
    }

    void EngineProcessor::release()
    {
        stopRecording();
        translateMonitor.disengage();
        translateMonitor.reset();
        if (inputHistoryBuffer.isEnabled())
            inputHistoryBuffer.markDeviceDiscontinuity (dsp::InputGapReason::deviceRestarted);
        if (ownedInstrument != nullptr)
            ownedInstrument->release();
        player.release();
        preparedSampleRate = 0.0;
        preparedInputs = 0;
        preparedBlockSize = 0;
    }

    void EngineProcessor::configureInputHistory (bool enabled, int firstInput, int numChannels, double durationSeconds)
    {
        firstInput = std::max (0, firstInput);
        numChannels = std::clamp (numChannels, 1, 2);
        durationSeconds = std::clamp (durationSeconds, 1.0, 600.0);

        const int prevFirst = inputHistoryFirst.load (std::memory_order_relaxed);
        const int prevCh = inputHistoryChannels.load (std::memory_order_relaxed);
        const bool sourceChanged = (firstInput != prevFirst || numChannels != prevCh);

        inputHistoryDesiredEnabled = enabled;
        inputHistoryDesiredSeconds = durationSeconds;
        inputHistoryFirst.store (firstInput, std::memory_order_relaxed);

        if (! enabled)
        {
            inputHistoryChannels.store (numChannels, std::memory_order_relaxed);
            inputHistoryBuffer.configure (false, 0.0, numChannels, 0.0);
            inputHistoryPrevPlaying = false;
            inputHistoryPrevEndBeat = 0.0;
            inputHistoryPrevEpoch = 0;
            return;
        }

        if (preparedSampleRate <= 0.0 || firstInput >= preparedInputs)
        {
            inputHistoryChannels.store (numChannels, std::memory_order_relaxed);
            inputHistoryBuffer.configure (false, 0.0, numChannels, 0.0);
            return;
        }

        const int effectiveCh = (numChannels >= 2 && firstInput + 1 < preparedInputs) ? 2 : 1;
        inputHistoryChannels.store (effectiveCh, std::memory_order_relaxed);
        if (sourceChanged)
            inputHistoryBuffer.clear();
        inputHistoryBuffer.configure (true, preparedSampleRate, effectiveCh, durationSeconds);
        inputHistoryPrevPlaying = false;
        inputHistoryPrevEndBeat = 0.0;
        inputHistoryPrevEpoch = 0;
    }

    void EngineProcessor::clearInputHistory()
    {
        inputHistoryBuffer.clear();
        inputHistoryPrevPlaying = false;
        inputHistoryPrevEndBeat = 0.0;
        inputHistoryPrevEpoch = 0;
    }

    void EngineProcessor::process (const float* const* inputs, int numInputs,
                                   float* const* outputs, int numOutputs,
                                   int numSamples) noexcept
    {
        const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const double blockDurSec = preparedSampleRate > 0.0 ? static_cast<double> (numSamples) / preparedSampleRate : 0.0;
        // Hardware MIDI events arriving during the previous block period map smoothly onto [0, numSamples-1].
        const double blockStartSec = (lastBlockEndSeconds > 0.0 && nowSec >= lastBlockEndSeconds
                                      && (nowSec - lastBlockEndSeconds) < blockDurSec * 4.0)
                                         ? lastBlockEndSeconds
                                         : std::max (0.0, nowSec - blockDurSec);
        lastBlockEndSeconds = nowSec;
        processWithBlockTime (inputs, numInputs, outputs, numOutputs, numSamples, blockStartSec);
    }

    void EngineProcessor::processWithBlockTime (const float* const* inputs, int numInputs,
                                                float* const* outputs, int numOutputs,
                                                int numSamples, double blockStartSeconds) noexcept
    {
        if (numSamples <= 0)
            return;

        const juce::ScopedNoDenormals noDenormals;   // the whole device callback (audit H1)
        insideProcess.store (true);  // seq_cst: pairs with setInstrument()
        const juce::ScopeGuard leave { [this] { insideProcess.store (false); } };

        // 1a. Retrospective physical-input history (P3-F01): tapped before arming, monitoring and mix.
        if (inputHistoryBuffer.isEnabled() && numInputs > 0 && inputs != nullptr)
        {
            const int first = inputHistoryFirst.load (std::memory_order_relaxed);
            const int chCount = inputHistoryChannels.load (std::memory_order_relaxed);
            if (first >= 0 && first < numInputs && inputs[first] != nullptr)
            {
                const float* ch0 = inputs[first];
                const float* ch1 = (chCount >= 2 && first + 1 < numInputs && inputs[first + 1] != nullptr)
                                       ? inputs[first + 1]
                                       : nullptr;
                const bool isPlayingNow = player.isPlaying();
                const double countInLeft = isPlayingNow ? player.countInBeatsLeft() : 0.0;
                const double startBeat = player.playheadBeat() - countInLeft;
                const double bpm = std::max (1.0, player.currentBpm());
                const double endBeat = isPlayingNow && preparedSampleRate > 0.0
                                           ? startBeat + static_cast<double> (numSamples) * bpm / (60.0 * preparedSampleRate)
                                           : startBeat;
                const auto epoch = player.transportEpoch();
                const bool wrapped = isPlayingNow && inputHistoryPrevPlaying
                                     && epoch == inputHistoryPrevEpoch
                                     && startBeat < inputHistoryPrevEndBeat - 1.0e-3;
                inputHistoryBuffer.writeBlock (ch0, ch1, numSamples, startBeat, endBeat, bpm, isPlayingNow, wrapped, epoch);
                inputHistoryPrevPlaying = isPlayingNow;
                inputHistoryPrevEndBeat = endBeat;
                inputHistoryPrevEpoch = epoch;
            }
        }

        // 1b. Input: meter and record the raw signal.
        if (numInputs > 0 && inputs != nullptr && inputs[0] != nullptr)
        {
            const auto l = blockPeak (inputs[0], numSamples);
            const auto r = numInputs > 1 && inputs[1] != nullptr ? blockPeak (inputs[1], numSamples) : l;
            inputPeaks.push (l, r);

            if (recording.load (std::memory_order_acquire))
            {
                const juce::SpinLock::ScopedTryLockType lock (writerLock);

                // If the message thread holds the lock it is starting or stopping the
                // recorder; dropping this one block is preferable to blocking.
                if (lock.isLocked() && writer != nullptr && numInputs >= writerFirst + writerChannels)
                {
                    if (recordStartBeat.load() <= noRecordStart)   // during a count-in the input starts before the playhead
                        recordStartBeat.store (player.playheadBeat() - player.countInBeatsLeft());
                    writer->write (inputs + writerFirst, numSamples);
                }
            }
        }

        if (numOutputs <= 0 || outputs == nullptr)
            return;

        // 2. Output starts silent; everything below adds to it. (The one-file player of spike 1
        //    that used to fill it was never used by the app and is gone, audit M11.)
        for (int ch = 0; ch < numOutputs; ++ch)
            if (outputs[ch] != nullptr)
                juce::FloatVectorOperations::clear (outputs[ch], numSamples);

        // 2b. Instrument plugin, fed by queued MIDI with sample-accurate hardware timestamps (P2-3, ADR-0177).
        midiBlock.clear();
        midiQueue.popAll ([this, blockStartSeconds, numSamples] (const MidiInputQueue::Event& e)
        {
            const int sampleOffset = MidiInputQueue::sampleOffsetForTimestamp (
                e.timestampSeconds, blockStartSeconds, preparedSampleRate, numSamples);
            midiBlock.addEvent (e.data, e.size, sampleOffset);
        });

        if (auto* plugin = activeInstrument.load())
            renderInstrument (*plugin, outputs, numOutputs, numSamples);

        // 2c. The song: arrangement, patterns, mixer. Live MIDI also plays the selected instrument.
        player.process (outputs, numOutputs, numSamples, midiBlock, inputs, numInputs);

        // 3. Optional software monitoring.
        if (monitoring.load (std::memory_order_acquire) && numInputs > 0 && inputs != nullptr)
        {
            for (int ch = 0; ch < std::min (numOutputs, 2); ++ch)
            {
                const auto* src = inputs[std::min (ch, numInputs - 1)];
                if (src == nullptr || outputs[ch] == nullptr)
                    continue;
                juce::FloatVectorOperations::add (outputs[ch], src, numSamples);
            }
        }

        // 4. Round-trip latency probe (impulse on output 1, listening on input 1).
        detector.processBlock (numInputs > 0 && inputs != nullptr ? inputs[0] : nullptr, outputs[0], numSamples);

        // 4b. Isolated Control Room / Monitor Bus (P2-1, ADR-0175) & Monitor-only Mr Translate (ADR-0200):
        //     Cue tap runs pre-Translate; Translate runs on validated isolated speaker feed only,
        //     strictly before Room-EQ/Dim/Mute/Mono/Speaker Trim; recording or latency probe disengages
        //     Translate cleanly before modifying any audio. Never instantiated in offline export or freeze.
        dsp::TranslateBlockContext translateCtx;
        translateCtx.spans = player.lastBlockSpans();
        translateCtx.numSpans = player.lastBlockSpanCount();
        translateCtx.directOutPairMask = player.lastDirectOutPairMask();
        if (recording.load (std::memory_order_acquire))
        {
            translateCtx.inhibitForSafety = true;
            translateCtx.inhibitReason = dsp::TranslateSafetyReason::recording;
        }
        else if (detector.state() != RoundTripState::idle)
        {
            translateCtx.inhibitForSafety = true;
            translateCtx.inhibitReason = dsp::TranslateSafetyReason::latencyProbe;
        }
        controlRoomBus.process (outputs, numOutputs, numSamples, &translateMonitor, translateCtx);

        // 5. Output guard: nothing over 0 dBFS, no NaN or infinity, and a runaway signal is
        //    faded to silence (ADR-0122). Transparent at normal levels.
        guard.process (outputs, numOutputs, numSamples);

        // 6. Output meters (what the speakers get).
        const auto l = outputs[0] != nullptr ? blockPeak (outputs[0], numSamples) : 0.0f;
        const auto r = numOutputs > 1 && outputs[1] != nullptr ? blockPeak (outputs[1], numSamples) : l;
        outputPeaks.push (l, r);
    }

    void EngineProcessor::renderInstrument (HostedPlugin& plugin, float* const* outputs, int numOutputs, int numSamples) noexcept
    {
        const auto capacity = instrumentBuffer.getNumSamples();
        if (capacity <= 0)
            return;   // not prepared: nothing to render into (and no endless loop, audit M11)
        bool firstChunk = true;
        const juce::MidiBuffer noMidi;

        // Devices may deliver blocks larger than announced; process in prepared-size chunks.
        for (int offset = 0; offset < numSamples; offset += capacity)
        {
            const auto n = std::min (capacity, numSamples - offset);
            instrumentBuffer.clear (0, n);

            plugin.process (instrumentBuffer.getArrayOfWritePointers(), instrumentBuffer.getNumChannels(), n,
                            firstChunk ? midiBlock : noMidi);
            firstChunk = false;

            for (int ch = 0; ch < std::min (numOutputs, 2); ++ch)   // the main pair; others carry direct outputs
                if (outputs[ch] != nullptr)
                    juce::FloatVectorOperations::add (outputs[ch] + offset,
                                                      instrumentBuffer.getReadPointer (std::min (ch, instrumentBuffer.getNumChannels() - 1)),
                                                      n);
        }
    }

    bool EngineProcessor::waitForAudioThreadToLeave() const noexcept
    {
        // After the pointer swap, any callback that starts later sees the new pointer.
        // Only a callback already inside process() can still hold the old one.
        const auto deadline = juce::Time::getMillisecondCounter() + 2000;
        while (insideProcess.load() && juce::Time::getMillisecondCounter() < deadline)
            std::this_thread::yield();
        return ! insideProcess.load();
    }

    core::Result EngineProcessor::setInstrument (std::unique_ptr<HostedPlugin> plugin)
    {
        if (plugin != nullptr && isPrepared())
        {
            std::string error;
            if (! plugin->prepare (preparedSampleRate, preparedBlockSize, error))
                return core::Result::failure (error);
        }

        activeInstrument.store (plugin != nullptr && isPrepared() ? plugin.get() : nullptr);
        const bool left = waitForAudioThreadToLeave();

        auto previous = std::move (ownedInstrument);
        ownedInstrument = std::move (plugin);

        if (! left)
        {
            // The device stalled inside process() and may still be running the old instrument:
            // releasing or freeing it now would pull it out from under the audio thread (audit H9).
            if (previous != nullptr)
                strandedInstruments.push_back (std::move (previous));
            return core::Result::success();
        }

        if (previous != nullptr)
        {
            previous->release();
            previous.reset();
        }
        // The audio thread has left since: anything stranded earlier is no longer in use.
        for (auto& stranded : strandedInstruments)
            stranded->release();
        strandedInstruments.clear();

        return core::Result::success();
    }

    core::Result EngineProcessor::startRecording (const std::filesystem::path& file, int firstInput, int numChannels)
    {
        if (! isPrepared())
            return core::Result::failure ("Open an audio device before recording.");

        if (preparedInputs <= 0)
            return core::Result::failure ("The current audio device has no active inputs.");
        if (numChannels <= 0)
            return core::Result::failure ("The track has no input. Choose one in the track's menu.");
        if (firstInput < 0 || firstInput >= preparedInputs)
            return core::Result::failure ("Input " + std::to_string (firstInput + 1) + " is not available on this device ("
                                          + std::to_string (preparedInputs) + (preparedInputs == 1 ? " input)." : " inputs)."));

        stopRecording();

        const auto juceFile = toJuceFile (file);

        if (const auto dir = juceFile.getParentDirectory(); ! dir.createDirectory())
            return core::Result::failure ("Cannot create folder: " + dir.getFullPathName().toStdString());

        // Never overwrite an existing take.
        if (juceFile.exists())
            return core::Result::failure ("A file already exists at " + core::pathToUtf8 (file));

        std::unique_ptr<juce::OutputStream> stream = juceFile.createOutputStream();

        if (stream == nullptr)
            return core::Result::failure ("Cannot write to " + core::pathToUtf8 (file));

        const int channels = std::min ({ preparedInputs - firstInput, numChannels, 2 });
        const auto options = juce::AudioFormatWriterOptions{}
                                 .withSampleRate (preparedSampleRate)
                                 .withNumChannels (channels)
                                 .withBitsPerSample (recordingBitDepth);

        juce::WavAudioFormat wav;
        auto newWriter = wav.createWriterFor (stream, options);

        if (newWriter == nullptr)
            return core::Result::failure ("Could not create a WAV writer for this device format.");

        auto threaded = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (newWriter.release(), diskThread, recorderFifoSamples);

        {
            const juce::SpinLock::ScopedLockType lock (writerLock);
            writer = std::move (threaded);
            writerChannels = channels;
            writerFirst = firstInput;
        }

        // Disengage monitor-only Mr Translate before the first recorded block (ISO08).
        translateMonitor.disengage();

        recordStartBeat.store (noRecordStart);
        recording.store (true, std::memory_order_release);
        return core::Result::success();
    }

    void EngineProcessor::stopRecording()
    {
        recording.store (false, std::memory_order_release);

        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> finished;
        {
            const juce::SpinLock::ScopedLockType lock (writerLock);
            finished = std::move (writer);
            writerChannels = 0;
        }
        // Destroying the ThreadedWriter flushes remaining samples and finalises the WAV header,
        // outside the lock so the audio thread is never kept waiting.
        finished.reset();
    }

    void EngineProcessor::startRoundTripMeasurement()
    {
        // Disengage monitor-only Mr Translate before arming the round-trip latency probe (ISO09).
        translateMonitor.disengage();
        if (isPrepared())
            detector.arm (preparedSampleRate);
    }

    void EngineProcessor::setTranslateReference (std::unique_ptr<dsp::TranslateReferenceBuffer> buffer)
    {
        const auto retireAfter = translateMonitor.processedBlockCount();
        const auto* nextRaw = buffer.get();
        (void) translateMonitor.swapReferenceBuffer (nextRaw);
        if (ownedTranslateRef != nullptr)
            retiredTranslateRefs.emplace_back (std::move (ownedTranslateRef), retireAfter);
        ownedTranslateRef = std::move (buffer);
        collectTranslateGarbage();
    }

    void EngineProcessor::collectTranslateGarbage()
    {
        if (retiredTranslateRefs.empty())
            return;
        const bool stopped = ! isPrepared();
        const auto currentBlock = translateMonitor.processedBlockCount();
        retiredTranslateRefs.erase (
            std::remove_if (retiredTranslateRefs.begin(), retiredTranslateRefs.end(),
                            [stopped, currentBlock] (const auto& entry)
                            {
                                return stopped || currentBlock > entry.second;
                            }),
            retiredTranslateRefs.end());
    }

    double EngineProcessor::lastRoundTripMilliseconds() const noexcept
    {
        const auto samples = detector.lastMeasurementSamples();
        return samples < 0 ? -1.0 : core::samplesToMilliseconds (samples, preparedSampleRate);
    }

    LevelReading EngineProcessor::takeInputPeak() noexcept  { return inputPeaks.take(); }
    LevelReading EngineProcessor::takeOutputPeak() noexcept { return outputPeaks.take(); }
}
