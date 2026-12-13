#include "ms/engine/EngineProcessor.h"

#include <ms/core/Paths.h>

#include <algorithm>
#include <cmath>
#include <thread>

namespace ms::engine
{
    namespace
    {
        constexpr int readAheadSamples = 32768;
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

    EngineProcessor::EngineProcessor (juce::TimeSliceThread& thread, bool useReadAhead)
        : diskThread (thread), readAhead (useReadAhead)
    {
        formatManager.registerBasicFormats();
    }

    EngineProcessor::~EngineProcessor()
    {
        [[maybe_unused]] auto ignored = setInstrument (nullptr);
        stopRecording();
        transport.setSource (nullptr);
    }

    void EngineProcessor::prepare (double sampleRate, int maximumBlockSize, int numInputChannels, int /*numOutputChannels*/)
    {
        // A device change while recording would mix sample rates in one file.
        stopRecording();

        preparedSampleRate = sampleRate;
        preparedBlockSize = maximumBlockSize;
        preparedInputs = numInputChannels;
        transport.prepareToPlay (maximumBlockSize, sampleRate);

        midiBlock.ensureSize (midiBlockBytes);
        instrumentBuffer.setSize (2, maximumBlockSize);
        player.prepare (sampleRate, maximumBlockSize);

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
        transport.releaseResources();
        if (ownedInstrument != nullptr)
            ownedInstrument->release();
        player.release();
        preparedSampleRate = 0.0;
        preparedInputs = 0;
        preparedBlockSize = 0;
    }

    void EngineProcessor::process (const float* const* inputs, int numInputs,
                                   float* const* outputs, int numOutputs,
                                   int numSamples) noexcept
    {
        if (numSamples <= 0)
            return;

        const juce::ScopedNoDenormals noDenormals;   // the whole device callback (audit H1)
        insideProcess.store (true);  // seq_cst: pairs with setInstrument()
        const juce::ScopeGuard leave { [this] { insideProcess.store (false); } };

        // 1. Input: meter and record the raw signal.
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

        // 2. Output: file playback (overwrites the buffers).
        {
            juce::AudioBuffer<float> outputBuffer (outputs, numOutputs, numSamples);  // wraps, no allocation
            const juce::AudioSourceChannelInfo info (&outputBuffer, 0, numSamples);
            transport.getNextAudioBlock (info);
        }

        // 2b. Instrument plugin, fed by queued MIDI (drained even with no instrument,
        //     so stale notes never pile up).
        midiBlock.clear();
        midiQueue.popAll ([this] (const MidiInputQueue::Event& e)
        {
            midiBlock.addEvent (e.data, e.size, 0);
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

        // 5. Output meters.
        const auto l = outputs[0] != nullptr ? blockPeak (outputs[0], numSamples) : 0.0f;
        const auto r = numOutputs > 1 && outputs[1] != nullptr ? blockPeak (outputs[1], numSamples) : l;
        outputPeaks.push (l, r);
    }

    void EngineProcessor::renderInstrument (HostedPlugin& plugin, float* const* outputs, int numOutputs, int numSamples) noexcept
    {
        const auto capacity = instrumentBuffer.getNumSamples();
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

    core::Result EngineProcessor::loadFile (const std::filesystem::path& file)
    {
        const auto juceFile = toJuceFile (file);

        if (! juceFile.existsAsFile())
            return core::Result::failure ("File not found: " + core::pathToUtf8 (file));

        std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (juceFile));

        if (reader == nullptr)
            return core::Result::failure ("Unsupported or unreadable audio file: " + core::pathToUtf8 (file));

        const auto fileSampleRate = reader->sampleRate;
        auto newSource = std::make_unique<juce::AudioFormatReaderSource> (reader.release(), true);

        transport.stop();
        transport.setSource (newSource.get(),
                             readAhead ? readAheadSamples : 0,
                             readAhead ? &diskThread : nullptr,
                             fileSampleRate,
                             2);
        readerSource = std::move (newSource);
        return core::Result::success();
    }

    void EngineProcessor::unloadFile()
    {
        transport.stop();
        transport.setSource (nullptr);
        readerSource.reset();
    }

    void EngineProcessor::play()                          { if (readerSource != nullptr) transport.start(); }
    void EngineProcessor::stop()                          { transport.stop(); }
    void EngineProcessor::setPositionSeconds (double s)   { transport.setPosition (std::max (0.0, s)); }
    double EngineProcessor::positionSeconds() const       { return transport.getCurrentPosition(); }
    double EngineProcessor::lengthSeconds() const         { return transport.getLengthInSeconds(); }
    bool EngineProcessor::isPlaying() const               { return transport.isPlaying(); }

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
        if (isPrepared())
            detector.arm (preparedSampleRate);
    }

    double EngineProcessor::lastRoundTripMilliseconds() const noexcept
    {
        const auto samples = detector.lastMeasurementSamples();
        return samples < 0 ? -1.0 : core::samplesToMilliseconds (samples, preparedSampleRate);
    }

    LevelReading EngineProcessor::takeInputPeak() noexcept  { return inputPeaks.take(); }
    LevelReading EngineProcessor::takeOutputPeak() noexcept { return outputPeaks.take(); }
}
