#include "MvsStandaloneEngine.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

namespace ms::mvs
{
    namespace
    {
        float dbToLin (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        std::string timestampToken()
        {
            const auto now = std::chrono::system_clock::now();
            const auto t = std::chrono::system_clock::to_time_t (now);
            std::tm tmBuf {};
           #if defined(_WIN32)
            gmtime_s (&tmBuf, &t);
           #else
            gmtime_r (&t, &tmBuf);
           #endif
            char buf[32];
            std::snprintf (buf, sizeof (buf), "%04d%02d%02d_%02d%02d%02d",
                           tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                           tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
            return std::string (buf);
        }

        std::shared_ptr<const std::pair<std::vector<float>, std::vector<float>>>
        readAudioFileToStereo (juce::AudioFormatManager& fm, const std::filesystem::path& path, double& outSr)
        {
            juce::File f (path.string());
            if (! f.existsAsFile())
                return nullptr;
            std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (f));
            if (! reader || reader->lengthInSamples <= 0)
                return nullptr;

            const int numSamples = static_cast<int> (std::min<juce::int64> (reader->lengthInSamples, 48000LL * 60 * 30));
            juce::AudioBuffer<float> buf (2, numSamples);
            buf.clear();
            reader->read (&buf, 0, numSamples, 0, true, true);
            outSr = reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0;

            auto pair = std::make_shared<std::pair<std::vector<float>, std::vector<float>>>();
            pair->first.assign (buf.getReadPointer (0), buf.getReadPointer (0) + numSamples);
            pair->second.assign (buf.getReadPointer (1), buf.getReadPointer (1) + numSamples);
            return pair;
        }
    }

    MvsStandaloneEngine::MvsStandaloneEngine()
        : effect (ms::dsp::mrVocalStudio::create()),
          scratchL (kScratchCap, 0.0f),
          scratchR (kScratchCap, 0.0f),
          dryCopyL (kScratchCap, 0.0f),
          dryCopyR (kScratchCap, 0.0f),
          session (makeDefaultSession()),
          analysisBaselineState (ms::dsp::mrVocalStudio::defaultRackState())
    {
        formatManager.registerBasicFormats();
        effect->prepare (48000.0, kScratchCap);
        effect->reset();

        const auto& dspSpecs = ms::dsp::mrVocalStudio::specs();
        for (int i = 0; i < outerParamCount && i < static_cast<int> (dspSpecs.size()); ++i)
        {
            effect->setParam (i, dspSpecs[static_cast<size_t> (i)].defaultValue);
            analysisBaselineOuter[static_cast<size_t> (i)] = dspSpecs[static_cast<size_t> (i)].defaultValue;
        }
        deviceManager.addChangeListener (this);
    }

    MvsStandaloneEngine::~MvsStandaloneEngine()
    {
        analysisWorker.cancelCurrent();
        stopRecordingWriter();
        shutdownAudioDevice();
        deviceManager.removeChangeListener (this);
    }

    bool MvsStandaloneEngine::initializeAudioDevice (bool openDefaultDevice)
    {
        if (! openDefaultDevice)
            return true;

        const auto err = deviceManager.initialiseWithDefaultDevices (2, 2);
        deviceManager.addAudioCallback (this);
        return err.isEmpty();
    }

    void MvsStandaloneEngine::shutdownAudioDevice()
    {
        deviceManager.removeAudioCallback (this);
        deviceManager.closeAudioDevice();
    }

    void MvsStandaloneEngine::setOutputMuted (bool muted) noexcept
    {
        outputMuted.store (muted, std::memory_order_release);
    }

    void MvsStandaloneEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
    {
        const double sr = (device != nullptr && device->getCurrentSampleRate() > 0.0) ? device->getCurrentSampleRate() : 48000.0;
        const int bs = (device != nullptr && device->getCurrentBufferSizeSamples() > 0) ? device->getCurrentBufferSizeSamples() : 512;
        currentSampleRate.store (sr, std::memory_order_release);
        effect->prepare (sr, std::max (kScratchCap, bs));
        effect->reset();
        captureRing.reset();
    }

    void MvsStandaloneEngine::audioDeviceStopped()
    {
        if (effect)
            effect->reset();
    }

    void MvsStandaloneEngine::changeListenerCallback (juce::ChangeBroadcaster*)
    {
        // Unplug recovery: if current device disappeared, keep safe muted state and stop recording cleanly
        if (deviceManager.getCurrentAudioDevice() == nullptr)
        {
            playing.store (false, std::memory_order_release);
            if (recording.load (std::memory_order_acquire))
                stopRecordingWriter();
        }
    }

    void MvsStandaloneEngine::audioDeviceIOCallbackWithContext (
        const float* const* inputChannelData, int numInputChannels,
        float* const* outputChannelData, int numOutputChannels,
        int numSamples, const juce::AudioIODeviceCallbackContext&)
    {
        juce::ScopedNoDenormals noDenormals;
        if (numSamples <= 0)
            return;

        for (int ch = 0; ch < numOutputChannels; ++ch)
            if (outputChannelData[ch] != nullptr)
                std::fill_n (outputChannelData[ch], numSamples, 0.0f);

        const double sr = currentSampleRate.load (std::memory_order_relaxed);
        const double bpm = bpmAtomic.load (std::memory_order_relaxed);
        const bool isPlaying = playing.load (std::memory_order_relaxed);
        const bool isRec = recording.load (std::memory_order_relaxed);
        const bool mon = monitorEnabled.load (std::memory_order_relaxed);
        const bool muted = outputMuted.load (std::memory_order_relaxed);
        const bool tone = testToneEnabled.load (std::memory_order_relaxed);

        std::shared_ptr<const AudioClipBuffer> takeClip;
        std::shared_ptr<const AudioClipBuffer> backingClip;
        if (isPlaying)
        {
            if (clipMutex.try_lock())
            {
                takeClip = activeTakeClip;
                backingClip = activeBackingClip;
                clipMutex.unlock();
            }
        }

        int offset = 0;
        while (offset < numSamples)
        {
            const int n = std::min (kScratchCap, numSamples - offset);

            // 1. Gather dry vocal input (either live mic input when armed/monitoring/recording, or take playback)
            std::fill_n (dryCopyL.data(), n, 0.0f);
            std::fill_n (dryCopyR.data(), n, 0.0f);

            const bool useLiveInput = (isRec || mon) && numInputChannels > 0 && inputChannelData[0] != nullptr;
            if (useLiveInput)
            {
                const float* in0 = inputChannelData[0] + offset;
                const float* in1 = (numInputChannels > 1 && inputChannelData[1] != nullptr) ? (inputChannelData[1] + offset) : in0;
                std::memcpy (dryCopyL.data(), in0, static_cast<size_t> (n) * sizeof (float));
                std::memcpy (dryCopyR.data(), in1, static_cast<size_t> (n) * sizeof (float));
            }
            else if (isPlaying && takeClip && ! takeClip->left.empty())
            {
                int64_t pos = playheadSample.load (std::memory_order_relaxed);
                const int64_t len = static_cast<int64_t> (takeClip->left.size());
                for (int i = 0; i < n; ++i)
                {
                    if (pos >= len)
                    {
                        if (loopEnabled.load (std::memory_order_relaxed))
                            pos = 0;
                        else
                        {
                            playing.store (false, std::memory_order_release);
                            break;
                        }
                    }
                    dryCopyL[static_cast<size_t> (i)] = takeClip->left[static_cast<size_t> (pos)];
                    dryCopyR[static_cast<size_t> (i)] = takeClip->right[static_cast<size_t> (pos)];
                    ++pos;
                }
                playheadSample.store (pos, std::memory_order_relaxed);
            }

            // Copy dry vocal to scratch for Mr. Vocal Studio rack processing
            std::memcpy (scratchL.data(), dryCopyL.data(), static_cast<size_t> (n) * sizeof (float));
            std::memcpy (scratchR.data(), dryCopyR.data(), static_cast<size_t> (n) * sizeof (float));

            // Push pre-rack vocal audio into analysis capture ring
            captureRing.push (scratchL.data(), scratchR.data(), n, sr);

            // Process through Mr. Vocal Studio DSP rack (backing track stays OUTSIDE vocal rack!)
            const double beat = (static_cast<double> (playheadSample.load (std::memory_order_relaxed)) / sr) * (bpm / 60.0);
            effect->setTransportBeat (beat, isPlaying);
            effect->process (scratchL.data(), scratchR.data(), n, nullptr, nullptr, bpm);

            // Push unprocessed DRY vocal + optional WET copy to lock-free recording FIFO
            if (isRec)
                recordFifo.push (dryCopyL.data(), dryCopyR.data(), scratchL.data(), scratchR.data(), n);

            // Mix output only when not muted
            if (! muted && numOutputChannels > 0)
            {
                const float bgGain = backingMuted.load (std::memory_order_relaxed) ? 0.0f : backingGainLin.load (std::memory_order_relaxed);
                const bool hearVocal = isPlaying || mon;

                for (int i = 0; i < n; ++i)
                {
                    float outL = hearVocal ? scratchL[static_cast<size_t> (i)] : 0.0f;
                    float outR = hearVocal ? scratchR[static_cast<size_t> (i)] : 0.0f;

                    if (isPlaying && backingClip && ! backingClip->left.empty() && bgGain > 0.0f)
                    {
                        const int64_t bPos = playheadSample.load (std::memory_order_relaxed) - (n - i);
                        if (bPos >= 0 && bPos < static_cast<int64_t> (backingClip->left.size()))
                        {
                            outL += backingClip->left[static_cast<size_t> (bPos)] * bgGain;
                            outR += backingClip->right[static_cast<size_t> (bPos)] * bgGain;
                        }
                    }

                    if (tone)
                    {
                        const float s = static_cast<float> (std::sin (testTonePhase) * 0.0630957); // -24 dBFS
                        testTonePhase += 2.0 * 3.14159265358979323846 * 440.0 / sr;
                        if (testTonePhase > 6.28318530717958647692) testTonePhase -= 6.28318530717958647692;
                        outL += s;
                        outR += s;
                    }

                    if (outputChannelData[0] != nullptr)
                        outputChannelData[0][offset + i] = outL;
                    if (numOutputChannels > 1 && outputChannelData[1] != nullptr)
                        outputChannelData[1][offset + i] = outR;
                }
            }

            offset += n;
        }
    }

    void MvsStandaloneEngine::startRecordingWriter()
    {
        if (recording.load (std::memory_order_acquire))
            return;

        recordFifo.reset();
        writerStopFlag.store (false, std::memory_order_release);

        std::filesystem::path recDir;
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            recDir = currentSessionPath.empty()
                ? (std::filesystem::temp_directory_path() / "MrVocalStudio_Takes")
                : (currentSessionPath.parent_path() / "media");
        }
        std::error_code ec;
        std::filesystem::create_directories (recDir, ec);

        const auto tok = timestampToken();
        activeDryRecordPath = recDir / ("take_" + tok + "_dry.wav");
        activeWetRecordPath = recordProcessedCopy.load (std::memory_order_acquire)
            ? (recDir / ("take_" + tok + "_processed.wav"))
            : std::filesystem::path {};

        {
            std::lock_guard<std::mutex> lock (stateMutex);
            session.recovery.dirty = true;
            session.recovery.partialTakePath = activeDryRecordPath.generic_string();
        }

        const double sr = currentSampleRate.load (std::memory_order_acquire);
        const auto dryPath = activeDryRecordPath;
        const auto wetPath = activeWetRecordPath;

        recording.store (true, std::memory_order_release);

        writerThread = std::thread ([this, sr, dryPath, wetPath]
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> dryStream (juce::File (dryPath.string()).createOutputStream());
            std::unique_ptr<juce::AudioFormatWriter> dryWriter;
            if (dryStream)
                dryWriter = wav.createWriterFor (dryStream,
                                                 juce::AudioFormatWriterOptions()
                                                     .withSampleRate (sr)
                                                     .withNumChannels (2)
                                                     .withBitsPerSample (24));

            std::unique_ptr<juce::AudioFormatWriter> wetWriter;
            if (! wetPath.empty())
            {
                std::unique_ptr<juce::OutputStream> wetStream (juce::File (wetPath.string()).createOutputStream());
                if (wetStream)
                    wetWriter = wav.createWriterFor (wetStream,
                                                     juce::AudioFormatWriterOptions()
                                                         .withSampleRate (sr)
                                                         .withNumChannels (2)
                                                         .withBitsPerSample (24));
            }

            std::vector<float> tmpL (4096), tmpR (4096), tmpWL (4096), tmpWR (4096);
            while (! writerStopFlag.load (std::memory_order_acquire) || recordFifo.fifo.getNumReady() > 0)
            {
                const int ready = recordFifo.fifo.getNumReady();
                if (ready <= 0)
                {
                    std::this_thread::sleep_for (std::chrono::milliseconds (5));
                    continue;
                }
                const int toRead = std::min (ready, 4096);
                const auto scope = recordFifo.fifo.read (toRead);
                int written = 0;
                if (scope.blockSize1 > 0)
                {
                    std::copy_n (recordFifo.dryL.data() + scope.startIndex1, scope.blockSize1, tmpL.data());
                    std::copy_n (recordFifo.dryR.data() + scope.startIndex1, scope.blockSize1, tmpR.data());
                    std::copy_n (recordFifo.wetL.data() + scope.startIndex1, scope.blockSize1, tmpWL.data());
                    std::copy_n (recordFifo.wetR.data() + scope.startIndex1, scope.blockSize1, tmpWR.data());
                    written += scope.blockSize1;
                }
                if (scope.blockSize2 > 0)
                {
                    std::copy_n (recordFifo.dryL.data() + scope.startIndex2, scope.blockSize2, tmpL.data() + written);
                    std::copy_n (recordFifo.dryR.data() + scope.startIndex2, scope.blockSize2, tmpR.data() + written);
                    std::copy_n (recordFifo.wetL.data() + scope.startIndex2, scope.blockSize2, tmpWL.data() + written);
                    std::copy_n (recordFifo.wetR.data() + scope.startIndex2, scope.blockSize2, tmpWR.data() + written);
                    written += scope.blockSize2;
                }
                if (written > 0)
                {
                    const float* dryPtrs[2] = { tmpL.data(), tmpR.data() };
                    if (dryWriter) dryWriter->writeFromFloatArrays (dryPtrs, 2, written);
                    const float* wetPtrs[2] = { tmpWL.data(), tmpWR.data() };
                    if (wetWriter) wetWriter->writeFromFloatArrays (wetPtrs, 2, written);
                }
            }
        });
    }

    void MvsStandaloneEngine::stopRecordingWriter()
    {
        if (! recording.exchange (false, std::memory_order_acq_rel))
            return;

        writerStopFlag.store (true, std::memory_order_release);
        if (writerThread.joinable())
            writerThread.join();

        if (! activeDryRecordPath.empty() && std::filesystem::exists (activeDryRecordPath))
        {
            pushUndoSnapshot();
            {
                std::lock_guard<std::mutex> lock (stateMutex);
                SessionTake take {};
                take.id = "take_" + std::to_string (session.takes.size() + 1);
                take.name = "Take " + std::to_string (session.takes.size() + 1);
                take.dryPath = activeDryRecordPath.generic_string();
                if (! activeWetRecordPath.empty() && std::filesystem::exists (activeWetRecordPath))
                    take.processedPath = activeWetRecordPath.generic_string();
                session.takes.push_back (std::move (take));
                session.activeTakeIndex = static_cast<int> (session.takes.size()) - 1;
                session.recovery.partialTakePath.clear();
            }
            reloadActiveTakeBuffer();
        }
    }

    void MvsStandaloneEngine::pushUndoSnapshot()
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        if (undoStack.size() >= 64)
            undoStack.erase (undoStack.begin());
        undoStack.push_back (session);
        redoStack.clear();
    }

    void MvsStandaloneEngine::reloadActiveTakeBuffer()
    {
        std::filesystem::path resolved;
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            if (session.activeTakeIndex >= 0 && session.activeTakeIndex < static_cast<int> (session.takes.size()))
            {
                const auto dir = currentSessionPath.empty() ? std::filesystem::path {} : currentSessionPath.parent_path();
                resolved = resolveSessionMediaPath (dir, session.takes[static_cast<size_t> (session.activeTakeIndex)].dryPath);
            }
        }
        double sr = 48000.0;
        std::shared_ptr<AudioClipBuffer> clip;
        if (! resolved.empty())
        {
            if (auto pair = readAudioFileToStereo (formatManager, resolved, sr))
            {
                clip = std::make_shared<AudioClipBuffer>();
                clip->left = pair->first;
                clip->right = pair->second;
                clip->sampleRate = sr;
            }
        }
        std::lock_guard<std::mutex> lock (clipMutex);
        activeTakeClip = clip;
        playheadSample.store (0, std::memory_order_release);
    }

    void MvsStandaloneEngine::reloadBackingBuffer()
    {
        std::filesystem::path resolved;
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            if (! session.backingTrack.path.empty())
            {
                const auto dir = currentSessionPath.empty() ? std::filesystem::path {} : currentSessionPath.parent_path();
                resolved = resolveSessionMediaPath (dir, session.backingTrack.path);
            }
            backingGainLin.store (dbToLin (session.backingTrack.gainDb), std::memory_order_release);
            backingMuted.store (session.backingTrack.muted, std::memory_order_release);
        }
        double sr = 48000.0;
        std::shared_ptr<AudioClipBuffer> clip;
        if (! resolved.empty())
        {
            if (auto pair = readAudioFileToStereo (formatManager, resolved, sr))
            {
                clip = std::make_shared<AudioClipBuffer>();
                clip->left = pair->first;
                clip->right = pair->second;
                clip->sampleRate = sr;
            }
        }
        std::lock_guard<std::mutex> lock (clipMutex);
        activeBackingClip = clip;
    }

    bool MvsStandaloneEngine::importTakeFile (const std::filesystem::path& filePath, std::string* errorOut)
    {
        double sr = 48000.0;
        auto pair = readAudioFileToStereo (formatManager, filePath, sr);
        if (! pair)
        {
            if (errorOut) *errorOut = "Could not read audio file (WAV/AIFF supported).";
            return false;
        }
        pushUndoSnapshot();
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            SessionTake take {};
            take.id = "take_" + std::to_string (session.takes.size() + 1);
            take.name = filePath.stem().string();
            take.dryPath = filePath.generic_string();
            session.takes.push_back (std::move (take));
            session.activeTakeIndex = static_cast<int> (session.takes.size()) - 1;
            session.recovery.dirty = true;
        }
        reloadActiveTakeBuffer();
        return true;
    }

    bool MvsStandaloneEngine::loadBackingTrack (const std::filesystem::path& filePath, std::string* errorOut)
    {
        double sr = 48000.0;
        auto pair = readAudioFileToStereo (formatManager, filePath, sr);
        if (! pair)
        {
            if (errorOut) *errorOut = "Could not read backing track (WAV/AIFF supported).";
            return false;
        }
        pushUndoSnapshot();
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            session.backingTrack.path = filePath.generic_string();
            session.recovery.dirty = true;
        }
        reloadBackingBuffer();
        return true;
    }

    void MvsStandaloneEngine::selectTake (int index)
    {
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            if (index >= 0 && index < static_cast<int> (session.takes.size()))
                session.activeTakeIndex = index;
        }
        reloadActiveTakeBuffer();
    }

    void MvsStandaloneEngine::setBackingMuted (bool muted)
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        session.backingTrack.muted = muted;
        backingMuted.store (muted, std::memory_order_release);
    }

    void MvsStandaloneEngine::setBackingGainDb (float gainDb)
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        session.backingTrack.gainDb = std::clamp (gainDb, -60.0f, 12.0f);
        backingGainLin.store (dbToLin (session.backingTrack.gainDb), std::memory_order_release);
    }

    void MvsStandaloneEngine::setLoopEnabled (bool loop)
    {
        loopEnabled.store (loop, std::memory_order_release);
        std::lock_guard<std::mutex> lock (stateMutex);
        session.loopEnabled = loop;
    }

    void MvsStandaloneEngine::setBpm (double bpm)
    {
        const double clamped = std::clamp (bpm, 20.0, 300.0);
        bpmAtomic.store (clamped, std::memory_order_release);
        std::lock_guard<std::mutex> lock (stateMutex);
        session.bpm = clamped;
    }

    SessionDocument MvsStandaloneEngine::currentSession() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        auto copy = session;
        for (int i = 0; i < outerParamCount; ++i)
            copy.outerParams[static_cast<size_t> (i)] = effect->param (i);
        copy.rackState = ms::dsp::mrVocalStudio::readRackState (*effect);
        return copy;
    }

    bool MvsStandaloneEngine::newSession()
    {
        standaloneStop();
        pushUndoSnapshot();
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            session = makeDefaultSession();
            currentSessionPath.clear();
        }
        loadInitPreset();
        reloadActiveTakeBuffer();
        reloadBackingBuffer();
        return true;
    }

    bool MvsStandaloneEngine::saveSession (const std::filesystem::path& path, std::string* errorOut)
    {
        auto doc = currentSession();
        doc.recovery.dirty = false;
        doc.recovery.autosaveTimestampUtc = timestampToken();
        if (! saveSessionFile (path, doc, errorOut))
            return false;
        std::lock_guard<std::mutex> lock (stateMutex);
        currentSessionPath = path;
        session.recovery.dirty = false;
        return true;
    }

    bool MvsStandaloneEngine::loadSession (const std::filesystem::path& path,
                                           std::vector<MissingMediaEntry>* missingOut,
                                           std::string* errorOut)
    {
        SessionDocument loaded;
        if (! loadSessionFile (path, loaded, errorOut))
            return false;

        standaloneStop();
        applyRackState (loaded.rackState);
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, loaded.outerParams[static_cast<size_t> (i)]);

        {
            std::lock_guard<std::mutex> lock (stateMutex);
            session = loaded;
            currentSessionPath = path;
            bpmAtomic.store (session.bpm, std::memory_order_release);
            loopEnabled.store (session.loopEnabled, std::memory_order_release);
        }

        if (missingOut != nullptr)
            *missingOut = findMissingSessionMedia (loaded, path.parent_path());

        reloadActiveTakeBuffer();
        reloadBackingBuffer();
        return true;
    }

    bool MvsStandaloneEngine::collectCurrentSessionMedia (std::string* errorOut)
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        if (currentSessionPath.empty())
        {
            if (errorOut) *errorOut = "Save the session first before collecting media.";
            return false;
        }
        return collectSessionMedia (session, currentSessionPath.parent_path(), errorOut);
    }

    bool MvsStandaloneEngine::undo()
    {
        SessionDocument prev;
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            if (undoStack.empty()) return false;
            redoStack.push_back (session);
            prev = std::move (undoStack.back());
            undoStack.pop_back();
            session = prev;
        }
        applyRackState (prev.rackState);
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, prev.outerParams[static_cast<size_t> (i)]);
        reloadActiveTakeBuffer();
        return true;
    }

    bool MvsStandaloneEngine::redo()
    {
        SessionDocument next;
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            if (redoStack.empty()) return false;
            undoStack.push_back (session);
            next = std::move (redoStack.back());
            redoStack.pop_back();
            session = next;
        }
        applyRackState (next.rackState);
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, next.outerParams[static_cast<size_t> (i)]);
        reloadActiveTakeBuffer();
        return true;
    }

    std::filesystem::path MvsStandaloneEngine::sessionFilePath() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        return currentSessionPath;
    }

    ExportResult MvsStandaloneEngine::exportAudioOffline (const ExportOptions& opts, const std::atomic<bool>* cancelFlag)
    {
        ExportResult res {};
        std::shared_ptr<const AudioClipBuffer> takeClip;
        std::shared_ptr<const AudioClipBuffer> backingClip;
        {
            std::lock_guard<std::mutex> lock (clipMutex);
            takeClip = activeTakeClip;
            backingClip = activeBackingClip;
        }
        if (! takeClip || takeClip->left.empty())
        {
            res.error = "No active take loaded to export.";
            return res;
        }

        const double srcSr = takeClip->sampleRate > 0.0 ? takeClip->sampleRate : 48000.0;
        const double dstSr = (opts.targetSampleRate > 0.0) ? opts.targetSampleRate : srcSr;
        const int totalIn = static_cast<int> (takeClip->left.size());
        const int tailSamples = opts.includeTail ? static_cast<int> (std::lround (opts.tailSeconds * srcSr)) : 0;

        int startSample = 0;
        int endSample = totalIn;
        if (opts.selectedRangeOnly)
        {
            const auto doc = currentSession();
            if (doc.selectionEndSec > doc.selectionStartSec)
            {
                startSample = std::clamp (static_cast<int> (std::lround (doc.selectionStartSec * srcSr)), 0, totalIn);
                endSample   = std::clamp (static_cast<int> (std::lround (doc.selectionEndSec * srcSr)), startSample, totalIn);
            }
        }

        const int renderLen = (endSample - startSample) + tailSamples;
        if (renderLen <= 0)
        {
            res.error = "Export range is empty.";
            return res;
        }

        // Detached DSP instance for offline render (zero interference with live audio thread)
        auto offlineEffect = ms::dsp::mrVocalStudio::create();
        offlineEffect->prepare (srcSr, 1024);
        offlineEffect->reset();
        ms::dsp::mrVocalStudio::applyRackState (*offlineEffect, readRackState());
        for (int i = 0; i < outerParamCount; ++i)
            offlineEffect->setParam (i, getOuterParam (i));
        ms::dsp::mrVocalStudio::clearTemporaryMonitorModes (*offlineEffect);

        std::vector<float> renderL (static_cast<size_t> (renderLen), 0.0f);
        std::vector<float> renderR (static_cast<size_t> (renderLen), 0.0f);
        for (int i = 0; i < (endSample - startSample); ++i)
        {
            renderL[static_cast<size_t> (i)] = takeClip->left[static_cast<size_t> (startSample + i)];
            renderR[static_cast<size_t> (i)] = takeClip->right[static_cast<size_t> (startSample + i)];
        }

        if (opts.sourceMode != ExportSourceMode::dryVocal)
        {
            const double bpm = bpmAtomic.load (std::memory_order_relaxed);
            for (int pos = 0; pos < renderLen; pos += 1024)
            {
                if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
                {
                    res.cancelled = true;
                    return res;
                }
                const int n = std::min (1024, renderLen - pos);
                offlineEffect->process (renderL.data() + pos, renderR.data() + pos, n, nullptr, nullptr, bpm);
            }
        }

        if (opts.sourceMode == ExportSourceMode::vocalPlusBacking && backingClip && ! backingClip->left.empty())
        {
            const float bgGain = backingMuted.load (std::memory_order_relaxed) ? 0.0f : backingGainLin.load (std::memory_order_relaxed);
            for (int i = 0; i < renderLen; ++i)
            {
                const int bi = startSample + i;
                if (bi >= 0 && bi < static_cast<int> (backingClip->left.size()))
                {
                    renderL[static_cast<size_t> (i)] += backingClip->left[static_cast<size_t> (bi)] * bgGain;
                    renderR[static_cast<size_t> (i)] += backingClip->right[static_cast<size_t> (bi)] * bgGain;
                }
            }
        }

        // Optional SRC
        if (std::abs (dstSr - srcSr) > 1.0)
        {
            const double ratio = srcSr / dstSr;
            const int dstLen = std::max (1, static_cast<int> (std::lround (static_cast<double> (renderLen) / ratio)));
            std::vector<float> resL (static_cast<size_t> (dstLen), 0.0f);
            std::vector<float> resR (static_cast<size_t> (dstLen), 0.0f);
            juce::LagrangeInterpolator interpL, interpR;
            interpL.process (ratio, renderL.data(), resL.data(), dstLen);
            interpR.process (ratio, renderR.data(), resR.data(), dstLen);
            renderL = std::move (resL);
            renderR = std::move (resR);
        }

        // Peak check + TPDF dither for 16-bit PCM
        float maxAbs = 0.0f;
        std::mt19937 rng (0x564F4341u);
        std::uniform_real_distribution<float> dist (-1.0f, 1.0f);
        const float lsb16 = 1.0f / 32768.0f;

        for (size_t i = 0; i < renderL.size(); ++i)
        {
            if (opts.bitDepth == ExportBitDepth::pcm16Dither)
            {
                renderL[i] += (dist (rng) + dist (rng)) * 0.5f * lsb16;
                renderR[i] += (dist (rng) + dist (rng)) * 0.5f * lsb16;
            }
            maxAbs = std::max (maxAbs, std::max (std::abs (renderL[i]), std::abs (renderR[i])));
        }
        res.peakDb = 20.0f * std::log10 (std::max (maxAbs, 1.0e-6f));
        res.clipped = (maxAbs > 1.0f);

        // RIFF INFO metadata
        std::unordered_map<juce::String, juce::String> meta;
        meta[juce::WavAudioFormat::riffInfoTitle]    = opts.metaTitle.empty() ? "Mr. Vocal Studio Export" : opts.metaTitle;
        meta[juce::WavAudioFormat::riffInfoArtist]   = opts.metaArtist.empty() ? publisherName : opts.metaArtist;
        meta[juce::WavAudioFormat::riffInfoSoftware] = juce::String (productName) + " " + productVersionString();

        juce::File outFile (opts.outputPath.string());
        outFile.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (outFile.createOutputStream());
        if (! stream)
        {
            res.error = "Could not create export WAV file.";
            return res;
        }

        juce::WavAudioFormat wav;
        const int bits = static_cast<int> (opts.bitDepth);
        std::unique_ptr<juce::AudioFormatWriter> writer = wav.createWriterFor (
            stream,
            juce::AudioFormatWriterOptions()
                .withSampleRate (dstSr)
                .withNumChannels (2)
                .withBitsPerSample (bits)
                .withMetadataValues (meta));
        if (! writer)
        {
            outFile.deleteFile();
            res.error = "Could not initialize WAV writer.";
            return res;
        }

        const int totalOut = static_cast<int> (renderL.size());
        for (int pos = 0; pos < totalOut; pos += 4096)
        {
            if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
            {
                writer.reset();
                outFile.deleteFile();
                res.cancelled = true;
                return res;
            }
            const int n = std::min (4096, totalOut - pos);
            const float* ptrs[2] = { renderL.data() + pos, renderR.data() + pos };
            writer->writeFromFloatArrays (ptrs, 2, n);
        }
        writer.reset();

        // Readback verify RIFF INFO metadata
        std::unique_ptr<juce::AudioFormatReader> verifyReader (wav.createReaderFor (outFile.createInputStream().release(), true));
        if (verifyReader)
            res.metadataVerified = verifyReader->metadataValues.getValue (juce::WavAudioFormat::riffInfoSoftware, "").isNotEmpty();

        res.ok = true;
        return res;
    }

    // ==============================================================================
    // MvsHostBridge implementation
    // ==============================================================================
    HostCapabilities MvsStandaloneEngine::capabilities() const noexcept
    {
        HostCapabilities c;
        c.isStandalone = true;
        c.isPlugin = false;
        c.canRecordAudio = true;
        c.canSyncSongInfo = true;
        c.hasHostTransport = false;
        c.hasExternalSidechain = false;
        return c;
    }

    float MvsStandaloneEngine::getOuterParam (int index) const noexcept { return effect->param (index); }
    void MvsStandaloneEngine::setOuterParam (int index, float value) { effect->setParam (index, value); }
    bool MvsStandaloneEngine::isBypassed() const noexcept { return ms::dsp::mrVocalStudio::isBypassed (*effect); }
    void MvsStandaloneEngine::setBypassed (bool bypassed) { ms::dsp::mrVocalStudio::setBypass (*effect, bypassed); }
    ms::dsp::mrVocalStudio::RackState MvsStandaloneEngine::readRackState() const { return ms::dsp::mrVocalStudio::readRackState (*effect); }
    bool MvsStandaloneEngine::applyRackState (const ms::dsp::mrVocalStudio::RackState& state, std::string* errorOut) { return ms::dsp::mrVocalStudio::applyRackState (*effect, state, errorOut); }
    std::string MvsStandaloneEngine::insertChild (std::string_view effectType, int insertIndex, std::string* errorOut) { return ms::dsp::mrVocalStudio::insertChild (*effect, effectType, insertIndex, errorOut); }
    bool MvsStandaloneEngine::removeChild (std::string_view childId) { return ms::dsp::mrVocalStudio::removeChild (*effect, childId); }
    bool MvsStandaloneEngine::moveChild (std::string_view childId, int newIndex) { return ms::dsp::mrVocalStudio::moveChild (*effect, childId, newIndex); }
    bool MvsStandaloneEngine::setChildBypass (std::string_view childId, bool bypassed) { return ms::dsp::mrVocalStudio::setChildBypass (*effect, childId, bypassed); }
    bool MvsStandaloneEngine::setChildLocked (std::string_view childId, bool locked) { return ms::dsp::mrVocalStudio::setChildLocked (*effect, childId, locked); }
    bool MvsStandaloneEngine::setChildMacroLinked (std::string_view childId, bool linked) { return ms::dsp::mrVocalStudio::setChildMacroLinked (*effect, childId, linked); }
    bool MvsStandaloneEngine::setChildParam (std::string_view childId, std::string_view paramId, float value) { return ms::dsp::mrVocalStudio::setChildParam (*effect, childId, paramId, value); }
    std::optional<float> MvsStandaloneEngine::getChildParam (std::string_view childId, std::string_view paramId) const { return ms::dsp::mrVocalStudio::getChildParam (*effect, childId, paramId); }
    bool MvsStandaloneEngine::applyChildPreset (std::string_view childId, std::string_view presetId) { return ms::dsp::mrVocalStudio::applyChildPreset (*effect, childId, presetId); }
    void MvsStandaloneEngine::setSoloChild (std::string_view childId) { ms::dsp::mrVocalStudio::setSoloChild (*effect, childId); }
    std::string MvsStandaloneEngine::soloChildId() const { return ms::dsp::mrVocalStudio::soloChildId (*effect); }
    void MvsStandaloneEngine::setSootherAudition (std::string_view childId, ms::dsp::mrSoother::AuditionMode mode, int listenBand) { ms::dsp::mrVocalStudio::setSootherAudition (*effect, childId, mode, listenBand); }
    void MvsStandaloneEngine::clearTemporaryMonitorModes() { ms::dsp::mrVocalStudio::clearTemporaryMonitorModes (*effect); }
    void MvsStandaloneEngine::captureAbSlot (int slot) { ms::dsp::mrVocalStudio::captureAbSlot (*effect, slot); }
    void MvsStandaloneEngine::switchAbSlot (int slot) { ms::dsp::mrVocalStudio::switchAbSlot (*effect, slot); }
    void MvsStandaloneEngine::copyAbSlot (int fromSlot, int toSlot) { ms::dsp::mrVocalStudio::copyAbSlot (*effect, fromSlot, toSlot); }
    void MvsStandaloneEngine::resetClip() { ms::dsp::mrVocalStudio::resetClip (*effect); }
    ms::dsp::mrVocalStudio::Telemetry MvsStandaloneEngine::readTelemetry() const noexcept { return ms::dsp::mrVocalStudio::readTelemetry (*effect); }

    bool MvsStandaloneEngine::loadFactoryPreset (std::string_view presetId)
    {
        ms::dsp::EffectType et = ms::dsp::EffectType::mrVocalStudio;
        const auto* preset = ms::dsp::findBuiltInPreset (presetId, &et);
        if (preset == nullptr || et != ms::dsp::EffectType::mrVocalStudio)
            return false;
        const auto values = ms::dsp::valuesFor (ms::dsp::EffectType::mrVocalStudio, *preset);
        for (int i = 0; i < outerParamCount && i < static_cast<int> (values.size()); ++i)
        {
            const auto& sp = ms::dsp::mrVocalStudio::specs()[static_cast<size_t> (i)];
            if (ms::dsp::mrVocalStudio::isKeyOrFollowParamId (sp.id))
                continue;
            setOuterParam (i, values[static_cast<size_t> (i)]);
        }
        return true;
    }

    void MvsStandaloneEngine::loadInitPreset()
    {
        const auto& dspSpecs = ms::dsp::mrVocalStudio::specs();
        for (int i = 0; i < outerParamCount && i < static_cast<int> (dspSpecs.size()); ++i)
            setOuterParam (i, dspSpecs[static_cast<size_t> (i)].defaultValue);
        applyRackState (ms::dsp::mrVocalStudio::defaultRackState());
    }

    PresetFileData MvsStandaloneEngine::exportPresetData (std::string_view name, std::string_view role, std::string_view collection) const
    {
        PresetFileData data {};
        data.schemaVersion = presetSchemaVersion;
        data.id = sanitizePortableMetadata (name, 64);
        data.name = sanitizePortableMetadata (name, 128);
        data.role = sanitizePortableMetadata (role, 64);
        data.collection = sanitizePortableMetadata (collection, 64);
        for (int i = 0; i < outerParamCount; ++i)
            data.outerParams[static_cast<size_t> (i)] = getOuterParam (i);
        data.rackState = readRackState();
        data.assignableMap = getAssignableMap();
        return data;
    }

    bool MvsStandaloneEngine::importPresetData (const PresetFileData& data, std::string* errorOut)
    {
        if (! applyRackState (data.rackState, errorOut))
            return false;
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, data.outerParams[static_cast<size_t> (i)]);
        std::lock_guard<std::mutex> lock (stateMutex);
        session.assignableMap = data.assignableMap;
        return true;
    }

    void MvsStandaloneEngine::triggerAnalyze()
    {
        std::vector<float> l, r;
        double sr = currentSampleRate.load (std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock (clipMutex);
            if (activeTakeClip && ! activeTakeClip->left.empty())
            {
                const int n = static_cast<int> (std::min<size_t> (activeTakeClip->left.size(), static_cast<size_t> (activeTakeClip->sampleRate * 12.0)));
                l.assign (activeTakeClip->left.begin(), activeTakeClip->left.begin() + n);
                r.assign (activeTakeClip->right.begin(), activeTakeClip->right.begin() + n);
                sr = activeTakeClip->sampleRate;
            }
        }
        if (l.empty())
            sr = captureRing.snapshot (l, r, static_cast<int> (sr * 8.0));

        {
            std::lock_guard<std::mutex> lock (stateMutex);
            analysisBaselineState = readRackState();
            for (int i = 0; i < outerParamCount; ++i)
                analysisBaselineOuter[static_cast<size_t> (i)] = getOuterParam (i);
        }
        analysisWorker.requestAnalyze (std::move (l), std::move (r), sr, {},
            [this] (uint64_t, ms::dsp::mrVocalStudio::VocalTakeAnalysis res)
            {
                std::lock_guard<std::mutex> lock (stateMutex);
                cachedTakeAnalysis = std::move (res);
            });
    }

    void MvsStandaloneEngine::triggerKeyFinder()
    {
        std::vector<float> l, r;
        double sr = currentSampleRate.load (std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock (clipMutex);
            if (activeBackingClip && ! activeBackingClip->left.empty())
            {
                const int n = static_cast<int> (std::min<size_t> (activeBackingClip->left.size(), static_cast<size_t> (activeBackingClip->sampleRate * 12.0)));
                l.assign (activeBackingClip->left.begin(), activeBackingClip->left.begin() + n);
                r.assign (activeBackingClip->right.begin(), activeBackingClip->right.begin() + n);
                sr = activeBackingClip->sampleRate;
            }
            else if (activeTakeClip && ! activeTakeClip->left.empty())
            {
                const int n = static_cast<int> (std::min<size_t> (activeTakeClip->left.size(), static_cast<size_t> (activeTakeClip->sampleRate * 12.0)));
                l.assign (activeTakeClip->left.begin(), activeTakeClip->left.begin() + n);
                r.assign (activeTakeClip->right.begin(), activeTakeClip->right.begin() + n);
                sr = activeTakeClip->sampleRate;
            }
        }
        if (l.empty())
            sr = captureRing.snapshot (l, r, static_cast<int> (sr * 8.0));

        analysisWorker.requestKeyFinder (std::move (l), std::move (r), sr,
            [this] (uint64_t, ms::dsp::mrVocalStudio::AudioKeyAnalysis res)
            {
                std::lock_guard<std::mutex> lock (stateMutex);
                cachedKeyAnalysis = std::move (res);
            });
    }

    void MvsStandaloneEngine::triggerReferenceMatch (const std::vector<float>& refL,
                                                     const std::vector<float>& refR,
                                                     double /*refSampleRate*/,
                                                     const ms::dsp::mrVocalStudio::ReferenceMatchOptions& options)
    {
        std::vector<float> ul, ur;
        double sr = currentSampleRate.load (std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock (clipMutex);
            if (activeTakeClip && ! activeTakeClip->left.empty())
            {
                const int n = static_cast<int> (std::min<size_t> (activeTakeClip->left.size(), static_cast<size_t> (activeTakeClip->sampleRate * 12.0)));
                ul.assign (activeTakeClip->left.begin(), activeTakeClip->left.begin() + n);
                ur.assign (activeTakeClip->right.begin(), activeTakeClip->right.begin() + n);
                sr = activeTakeClip->sampleRate;
            }
        }
        if (ul.empty())
            sr = captureRing.snapshot (ul, ur, static_cast<int> (sr * 8.0));

        std::array<float, outerParamCount> baseOuter {};
        for (int i = 0; i < outerParamCount; ++i)
            baseOuter[static_cast<size_t> (i)] = getOuterParam (i);
        auto baseState = readRackState();

        analysisWorker.requestReferenceMatch (std::move (ul), std::move (ur), refL, refR, sr,
            std::move (baseState), baseOuter, options,
            [this] (uint64_t, ms::dsp::mrVocalStudio::ReferenceMatchReport rep)
            {
                std::lock_guard<std::mutex> lock (stateMutex);
                cachedRefReport = std::move (rep);
            });
    }

    void MvsStandaloneEngine::cancelBackgroundAnalysis() { analysisWorker.cancelCurrent(); }
    bool MvsStandaloneEngine::isAnalysisBusy() const noexcept { return analysisWorker.isBusy(); }

    std::optional<ms::dsp::mrVocalStudio::VocalTakeAnalysis> MvsStandaloneEngine::lastTakeAnalysis() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        return cachedTakeAnalysis;
    }

    void MvsStandaloneEngine::applyTakeAnalysis (float analyzerMix01, const ms::dsp::mrVocalStudio::AnalysisApplySelection& sel)
    {
        std::optional<ms::dsp::mrVocalStudio::VocalTakeAnalysis> ta;
        ms::dsp::mrVocalStudio::RackState baseState;
        std::array<float, outerParamCount> baseOuter {};
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            ta = cachedTakeAnalysis;
            baseState = analysisBaselineState;
            baseOuter = analysisBaselineOuter;
        }
        if (! ta.has_value() || ! ta->valid) return;
        std::array<float, outerParamCount> outOuter {};
        const auto blended = ms::dsp::mrVocalStudio::buildAnalysisBlendedState (
            baseState, baseOuter, *ta, std::clamp (analyzerMix01, 0.0f, 1.0f), sel, outOuter);
        applyRackState (blended);
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, outOuter[static_cast<size_t> (i)]);
    }

    std::optional<ms::dsp::mrVocalStudio::AudioKeyAnalysis> MvsStandaloneEngine::lastKeyAnalysis() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        return cachedKeyAnalysis;
    }

    void MvsStandaloneEngine::applyDetectedKey (int tonic, int scaleIndex)
    {
        setOuterParam (ms::dsp::mrVocalStudio::manualKeyIndex, static_cast<float> (std::clamp (tonic, 0, 11)));
        setOuterParam (ms::dsp::mrVocalStudio::manualScaleIndex, static_cast<float> (std::clamp (scaleIndex, 0, 5)));
        std::lock_guard<std::mutex> lock (stateMutex);
        session.keyTonic = std::clamp (tonic, 0, 11);
        session.keyScale = std::clamp (scaleIndex, 0, 5);
    }

    std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> MvsStandaloneEngine::lastReferenceReport() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        return cachedRefReport;
    }

    void MvsStandaloneEngine::applyReferenceMatch (float /*strength01*/)
    {
        std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> rep;
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            rep = cachedRefReport;
        }
        if (! rep.has_value() || ! rep->valid) return;
        applyRackState (rep->proposedState);
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, rep->proposedOuter[static_cast<size_t> (i)]);
    }

    void MvsStandaloneEngine::restoreReferenceMatch()
    {
        std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> rep;
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            rep = cachedRefReport;
        }
        if (! rep.has_value() || ! rep->valid) return;
        applyRackState (rep->restoreState);
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, rep->restoreOuter[static_cast<size_t> (i)]);
    }

    void MvsStandaloneEngine::triggerMoment (ms::dsp::mrVocalStudio::MomentKind kind)
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        TimedMomentItem item {};
        item.kind = static_cast<int> (kind);
        item.startSec = static_cast<double> (playheadSample.load (std::memory_order_relaxed)) / currentSampleRate.load (std::memory_order_relaxed);
        item.endSec = item.startSec + 1.0;
        session.moments.push_back (item);
        session.recovery.dirty = true;
    }

    AssignableMap MvsStandaloneEngine::getAssignableMap() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        return session.assignableMap;
    }

    bool MvsStandaloneEngine::setAssignableBinding (int slotIndex, const AssignableBinding& binding)
    {
        if (slotIndex < 0 || slotIndex >= assignSlotCount) return false;
        std::lock_guard<std::mutex> lock (stateMutex);
        session.assignableMap[static_cast<size_t> (slotIndex)] = binding;
        return true;
    }

    void MvsStandaloneEngine::clearAssignableBinding (int slotIndex)
    {
        if (slotIndex < 0 || slotIndex >= assignSlotCount) return;
        std::lock_guard<std::mutex> lock (stateMutex);
        session.assignableMap[static_cast<size_t> (slotIndex)] = {};
    }

    StandaloneStatus MvsStandaloneEngine::standaloneStatus() const
    {
        StandaloneStatus st {};
        st.playing = playing.load (std::memory_order_acquire);
        st.recording = recording.load (std::memory_order_acquire);
        st.armed = armed.load (std::memory_order_acquire);
        st.monitorEnabled = monitorEnabled.load (std::memory_order_acquire);
        st.outputMuted = outputMuted.load (std::memory_order_acquire);
        st.loopEnabled = loopEnabled.load (std::memory_order_acquire);
        st.feedbackRiskWarning = st.monitorEnabled && ! st.outputMuted;
        const double sr = currentSampleRate.load (std::memory_order_relaxed);
        st.positionSec = static_cast<double> (playheadSample.load (std::memory_order_relaxed)) / std::max (1.0, sr);
        st.bpm = bpmAtomic.load (std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lock (clipMutex);
            if (activeTakeClip)
                st.durationSec = static_cast<double> (activeTakeClip->left.size()) / std::max (1.0, activeTakeClip->sampleRate);
        }
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            st.activeTakeIndex = session.activeTakeIndex;
            st.takeCount = static_cast<int> (session.takes.size());
            st.sessionName = session.sessionName;
            st.sessionDirty = session.recovery.dirty;
            st.readOnlyNewerSchema = session.readOnlyNewerSchema;
        }
        if (auto* dev = deviceManager.getCurrentAudioDevice())
            st.deviceSummary = dev->getName().toStdString();
        else
            st.deviceSummary = "No Audio Device";
        return st;
    }

    void MvsStandaloneEngine::standalonePlayToggle()
    {
        if (outputMuted.load (std::memory_order_acquire))
            outputMuted.store (false, std::memory_order_release);
        playing.store (! playing.load (std::memory_order_acquire), std::memory_order_release);
    }

    void MvsStandaloneEngine::standaloneStop()
    {
        playing.store (false, std::memory_order_release);
        if (recording.load (std::memory_order_acquire))
            stopRecordingWriter();
        playheadSample.store (0, std::memory_order_release);
    }

    void MvsStandaloneEngine::standaloneRecordToggle()
    {
        if (recording.load (std::memory_order_acquire))
        {
            stopRecordingWriter();
        }
        else
        {
            armed.store (true, std::memory_order_release);
            startRecordingWriter();
        }
    }

    void MvsStandaloneEngine::standaloneArmToggle()
    {
        armed.store (! armed.load (std::memory_order_acquire), std::memory_order_release);
    }

    void MvsStandaloneEngine::standaloneMonitorToggle()
    {
        const bool next = ! monitorEnabled.load (std::memory_order_acquire);
        monitorEnabled.store (next, std::memory_order_release);
        if (next && outputMuted.load (std::memory_order_acquire))
            outputMuted.store (false, std::memory_order_release);
    }

    void MvsStandaloneEngine::standaloneOpenAudioSettings() { if (onRequestOpenAudioSettings) onRequestOpenAudioSettings(); }
    void MvsStandaloneEngine::standaloneSaveSession()       { if (onRequestSaveSession) onRequestSaveSession(); }
    void MvsStandaloneEngine::standaloneOpenSession()       { if (onRequestOpenSession) onRequestOpenSession(); }
    void MvsStandaloneEngine::standaloneExportAudio()       { if (onRequestExportAudio) onRequestExportAudio(); }
}
