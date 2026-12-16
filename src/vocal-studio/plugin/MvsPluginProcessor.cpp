#include "MvsPluginProcessor.h"
#include "MvsPluginEditor.h"

#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ms::mvs
{
    namespace
    {
        constexpr size_t kMaxPluginStateBytes = 262144; // 256 KB

        juce::StringArray splitChoices (const std::string& pipeList)
        {
            juce::StringArray arr;
            arr.addTokens (juce::String (pipeList), "|", "");
            if (arr.isEmpty())
                arr.add ("Default");
            return arr;
        }
    }

    MvsPluginProcessor::MvsPluginProcessor()
        : AudioProcessor (BusesProperties()
                              .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
                              .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)
                              .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)),
          effect (ms::dsp::mrVocalStudio::create()),
          scratchL (kMinScratchCapacity, 0.0f),
          scratchR (kMinScratchCapacity, 0.0f),
          scScratchL (kMinScratchCapacity, 0.0f),
          scScratchR (kMinScratchCapacity, 0.0f),
          analysisBaselineState (ms::dsp::mrVocalStudio::defaultRackState())
    {
        const auto& manifest = frozenParamManifest();

        // 0..29: 30 frozen outer parameters
        for (int i = 0; i < outerParamCount; ++i)
        {
            const auto& d = manifest[static_cast<size_t> (i)];
            juce::ParameterID pid { d.id, 1 };
            if (d.toggle)
            {
                auto* p = new juce::AudioParameterBool (pid, d.name, d.defaultValue > 0.5f);
                addParameter (p);
                outerParams[static_cast<size_t> (i)] = p;
            }
            else if (! d.choices.empty())
            {
                auto* p = new juce::AudioParameterChoice (pid, d.name, splitChoices (d.choices),
                                                          static_cast<int> (std::lround (d.defaultValue)));
                addParameter (p);
                outerParams[static_cast<size_t> (i)] = p;
            }
            else
            {
                juce::NormalisableRange<float> range (d.minValue, d.maxValue);
                if (d.logarithmic && d.minValue > 0.0f && d.maxValue > d.minValue)
                    range.setSkewForCentre (std::sqrt (d.minValue * d.maxValue));
                auto* p = new juce::AudioParameterFloat (pid, d.name, range, d.defaultValue);
                addParameter (p);
                outerParams[static_cast<size_t> (i)] = p;
            }
            effect->setParam (i, d.defaultValue);
            analysisBaselineOuter[static_cast<size_t> (i)] = d.defaultValue;
        }

        // 30: Global Bypass
        {
            const auto& d = manifest[globalBypassParamIndex];
            bypassParam = new juce::AudioParameterBool (juce::ParameterID { d.id, 1 }, d.name, false);
            addParameter (bypassParam);
        }

        // 31: Moment Trigger (0..12)
        {
            const auto& d = manifest[momentTriggerParamIndex];
            momentParam = new juce::AudioParameterChoice (juce::ParameterID { d.id, 1 }, d.name,
                                                          splitChoices (d.choices), 0);
            addParameter (momentParam);
        }

        // 32..47: 16 Assignable Automation Slots
        for (int slot = 0; slot < assignSlotCount; ++slot)
        {
            const auto& d = manifest[static_cast<size_t> (assignSlotBaseIndex + slot)];
            auto* p = new juce::AudioParameterFloat (juce::ParameterID { d.id, 1 }, d.name,
                                                     juce::NormalisableRange<float> (d.minValue, d.maxValue), d.defaultValue);
            addParameter (p);
            p->addListener (this);
            assignParams[static_cast<size_t> (slot)] = p;
            lastAssignValues[static_cast<size_t> (slot)] = d.defaultValue;
        }
    }

    MvsPluginProcessor::~MvsPluginProcessor()
    {
        cancelPendingUpdate();
        for (auto* p : assignParams)
            if (p != nullptr)
                p->removeListener (this);
        analysisWorker.cancelCurrent();
    }

    void MvsPluginProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
    {
        preparedSampleRate = std::clamp (sampleRate, 8000.0, 384000.0);
        preparedBlockSize = std::max (1, samplesPerBlock);

        const size_t cap = static_cast<size_t> (std::max (kMinScratchCapacity, preparedBlockSize));
        scratchL.assign (cap, 0.0f);
        scratchR.assign (cap, 0.0f);
        scScratchL.assign (cap, 0.0f);
        scScratchR.assign (cap, 0.0f);

        effect->prepare (preparedSampleRate, static_cast<int> (cap));
        effect->reset();
        captureRing.reset();

        const int lat = effect->latencySamples();
        reportedLatency.store (lat, std::memory_order_release);
        setLatencySamples (lat);
    }

    void MvsPluginProcessor::releaseResources()
    {
        if (effect)
            effect->reset();
    }

    bool MvsPluginProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
    {
        const auto mainIn  = layouts.getMainInputChannelSet();
        const auto mainOut = layouts.getMainOutputChannelSet();

        const bool validMain =
            (mainIn == juce::AudioChannelSet::mono()   && mainOut == juce::AudioChannelSet::mono()) ||
            (mainIn == juce::AudioChannelSet::stereo() && mainOut == juce::AudioChannelSet::stereo()) ||
            (mainIn == juce::AudioChannelSet::mono()   && mainOut == juce::AudioChannelSet::stereo());
        if (! validMain)
            return false;

        if (layouts.inputBuses.size() > 1)
        {
            const auto sc = layouts.getChannelSet (true, 1);
            if (! sc.isDisabled()
                && sc != juce::AudioChannelSet::mono()
                && sc != juce::AudioChannelSet::stereo())
                return false;
        }
        return true;
    }

    double MvsPluginProcessor::getTailLengthSeconds() const
    {
        return isBypassed() ? 0.0 : 2.5;
    }

    void MvsPluginProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
    {
        juce::ScopedNoDenormals noDenormals;
        struct AudioCallbackScope
        {
            std::atomic<bool>& flag;
            explicit AudioCallbackScope (std::atomic<bool>& f) noexcept : flag (f) { flag.store (true, std::memory_order_release); }
            ~AudioCallbackScope() noexcept { flag.store (false, std::memory_order_release); }
        } audioScope (inAudioCallback);

        const int totalSamples = buffer.getNumSamples();
        if (totalSamples <= 0)
            return;

        // Read host transport & tempo lock-free
        double bpm = 120.0;
        double beatPos = 0.0;
        bool isPlaying = false;
        if (auto* ph = getPlayHead())
        {
            if (const auto pos = ph->getPosition())
            {
                if (const auto b = pos->getBpm(); b.hasValue() && *b > 10.0 && *b < 400.0)
                    bpm = *b;
                if (const auto ppq = pos->getPpqPosition(); ppq.hasValue())
                    beatPos = *ppq;
                isPlaying = pos->getIsPlaying();
            }
        }
        effect->setTransportBeat (beatPos, isPlaying);

        // Track incoming MIDI note for harmony/pitch without allocating
        for (const auto meta : midiMessages)
        {
            const auto msg = meta.getMessage();
            if (msg.isNoteOn())
                lastMidiNote.store (msg.getNoteNumber(), std::memory_order_relaxed);
        }

        // Sync frozen 30 outer params + global bypass lock-free
        for (int i = 0; i < outerParamCount; ++i)
        {
            if (auto* p = outerParams[static_cast<size_t> (i)])
                effect->setParam (i, p->convertFrom0to1 (p->getValue()));
        }
        const bool bypassed = (bypassParam != nullptr) && bypassParam->get();
        ms::dsp::mrVocalStudio::setBypass (*effect, bypassed);

        // Never leave temporary monitor modes active during offline render
        if (isNonRealtime())
            ms::dsp::mrVocalStudio::clearTemporaryMonitorModes (*effect);

        auto mainBus = getBusBuffer (buffer, true, 0);
        auto outBus  = getBusBuffer (buffer, false, 0);
        const int mainInCh  = mainBus.getNumChannels();
        const int mainOutCh = outBus.getNumChannels();
        if (mainOutCh <= 0)
            return;

        // Optional external sidechain (never mixed into main output)
        bool hasSidechain = false;
        int scCh = 0;
        const float* scIn0 = nullptr;
        const float* scIn1 = nullptr;
        if (getBusCount (true) > 1)
        {
            auto* scBus = getBus (true, 1);
            if (scBus != nullptr && scBus->isEnabled())
            {
                auto scBuf = getBusBuffer (buffer, true, 1);
                scCh = scBuf.getNumChannels();
                if (scCh > 0)
                {
                    scIn0 = scBuf.getReadPointer (0);
                    scIn1 = (scCh > 1) ? scBuf.getReadPointer (1) : scIn0;
                    hasSidechain = true;
                }
            }
        }

        // Process in bounded slices <= scratchL.size() (zero audio-thread allocations even on oversized blocks)
        const int maxSlice = static_cast<int> (scratchL.size());
        int offset = 0;
        while (offset < totalSamples)
        {
            const int n = std::min (maxSlice, totalSamples - offset);
            const float* in0 = (mainInCh > 0) ? mainBus.getReadPointer (0, offset) : nullptr;
            const float* in1 = (mainInCh > 1) ? mainBus.getReadPointer (1, offset) : in0;

            if (in0 != nullptr)
                std::memcpy (scratchL.data(), in0, static_cast<size_t> (n) * sizeof (float));
            else
                std::fill_n (scratchL.data(), n, 0.0f);

            if (in1 != nullptr)
                std::memcpy (scratchR.data(), in1, static_cast<size_t> (n) * sizeof (float));
            else
                std::memcpy (scratchR.data(), scratchL.data(), static_cast<size_t> (n) * sizeof (float));

            // Push pre-rack audio to lock-free capture ring
            captureRing.push (scratchL.data(), scratchR.data(), n, preparedSampleRate);

            const float* scL = nullptr;
            const float* scR = nullptr;
            if (hasSidechain && scIn0 != nullptr)
            {
                std::memcpy (scScratchL.data(), scIn0 + offset, static_cast<size_t> (n) * sizeof (float));
                std::memcpy (scScratchR.data(), scIn1 + offset, static_cast<size_t> (n) * sizeof (float));
                scL = scScratchL.data();
                scR = scScratchR.data();
            }

            effect->process (scratchL.data(), scratchR.data(), n, scL, scR, bpm);

            if (mainOutCh == 1)
            {
                float* dst = outBus.getWritePointer (0, offset);
                for (int i = 0; i < n; ++i)
                    dst[i] = 0.5f * (scratchL[static_cast<size_t> (i)] + scratchR[static_cast<size_t> (i)]);
            }
            else
            {
                std::memcpy (outBus.getWritePointer (0, offset), scratchL.data(), static_cast<size_t> (n) * sizeof (float));
                std::memcpy (outBus.getWritePointer (1, offset), scratchR.data(), static_cast<size_t> (n) * sizeof (float));
            }
            offset += n;
        }

        // Report latency updates on Tracking/Mixing switch
        const int lat = effect->latencySamples();
        if (lat != reportedLatency.load (std::memory_order_relaxed))
        {
            reportedLatency.store (lat, std::memory_order_release);
            setLatencySamples (lat);
        }
    }

    juce::AudioProcessorEditor* MvsPluginProcessor::createEditor()
    {
        return new MvsPluginEditor (*this);
    }

    void MvsPluginProcessor::getStateInformation (juce::MemoryBlock& destData)
    {
        PresetFileData pkg = exportPresetData ("PluginState", "Lead Vocal", "HostState");
        const std::string json = encodePresetJson (pkg);
        destData.replaceAll (json.data(), json.size());
    }

    void MvsPluginProcessor::setStateInformation (const void* data, int sizeInBytes)
    {
        if (data == nullptr || sizeInBytes <= 0 || static_cast<size_t> (sizeInBytes) > kMaxPluginStateBytes)
            return;

        std::string_view text (static_cast<const char*> (data), static_cast<size_t> (sizeInBytes));
        PresetFileData decoded;
        if (! decodePresetJson (text, decoded))
            return; // Atomic: preserve existing state untouched on corrupt/unknown input

        importPresetData (decoded);
    }

    // ==============================================================================
    // MvsHostBridge implementation
    // ==============================================================================
    HostCapabilities MvsPluginProcessor::capabilities() const noexcept
    {
        HostCapabilities c;
        c.isStandalone = false;
        c.isPlugin = true;
        c.canRecordAudio = false;
        c.canSyncSongInfo = false;
        c.hasHostTransport = true;
        c.hasExternalSidechain = true;
        return c;
    }

    float MvsPluginProcessor::getOuterParam (int index) const noexcept
    {
        if (index < 0 || index >= outerParamCount)
            return 0.0f;
        if (auto* p = outerParams[static_cast<size_t> (index)])
            return p->convertFrom0to1 (p->getValue());
        return effect->param (index);
    }

    void MvsPluginProcessor::setOuterParam (int index, float value)
    {
        if (index < 0 || index >= outerParamCount)
            return;
        if (auto* p = outerParams[static_cast<size_t> (index)])
            p->setValueNotifyingHost (p->convertTo0to1 (value));
        syncParamToDsp (index, value);
    }

    void MvsPluginProcessor::syncParamToDsp (int outerIndex, float value) noexcept
    {
        if (effect)
            effect->setParam (outerIndex, value);
    }

    void MvsPluginProcessor::beginParamGesture (int pluginParamIndex)
    {
        if (pluginParamIndex >= 0 && pluginParamIndex < outerParamCount && outerParams[static_cast<size_t> (pluginParamIndex)])
            outerParams[static_cast<size_t> (pluginParamIndex)]->beginChangeGesture();
    }

    void MvsPluginProcessor::endParamGesture (int pluginParamIndex)
    {
        if (pluginParamIndex >= 0 && pluginParamIndex < outerParamCount && outerParams[static_cast<size_t> (pluginParamIndex)])
            outerParams[static_cast<size_t> (pluginParamIndex)]->endChangeGesture();
    }

    bool MvsPluginProcessor::isBypassed() const noexcept
    {
        return bypassParam != nullptr ? bypassParam->get() : ms::dsp::mrVocalStudio::isBypassed (*effect);
    }

    void MvsPluginProcessor::setBypassed (bool bypassed)
    {
        if (bypassParam != nullptr)
            bypassParam->setValueNotifyingHost (bypassed ? 1.0f : 0.0f);
        ms::dsp::mrVocalStudio::setBypass (*effect, bypassed);
    }

    ms::dsp::mrVocalStudio::RackState MvsPluginProcessor::readRackState() const
    {
        applyAssignableSlotsIfChanged();
        return ms::dsp::mrVocalStudio::readRackState (*effect);
    }

    bool MvsPluginProcessor::applyRackState (const ms::dsp::mrVocalStudio::RackState& state, std::string* errorOut)
    {
        return ms::dsp::mrVocalStudio::applyRackState (*effect, state, errorOut);
    }

    std::string MvsPluginProcessor::insertChild (std::string_view effectType, int insertIndex, std::string* errorOut)
    {
        return ms::dsp::mrVocalStudio::insertChild (*effect, effectType, insertIndex, errorOut);
    }

    bool MvsPluginProcessor::removeChild (std::string_view childId) { return ms::dsp::mrVocalStudio::removeChild (*effect, childId); }
    bool MvsPluginProcessor::moveChild (std::string_view childId, int newIndex) { return ms::dsp::mrVocalStudio::moveChild (*effect, childId, newIndex); }
    bool MvsPluginProcessor::setChildBypass (std::string_view childId, bool bypassed) { return ms::dsp::mrVocalStudio::setChildBypass (*effect, childId, bypassed); }
    bool MvsPluginProcessor::setChildLocked (std::string_view childId, bool locked) { return ms::dsp::mrVocalStudio::setChildLocked (*effect, childId, locked); }
    bool MvsPluginProcessor::setChildMacroLinked (std::string_view childId, bool linked) { return ms::dsp::mrVocalStudio::setChildMacroLinked (*effect, childId, linked); }
    bool MvsPluginProcessor::setChildParam (std::string_view childId, std::string_view paramId, float value) { return ms::dsp::mrVocalStudio::setChildParam (*effect, childId, paramId, value); }
    std::optional<float> MvsPluginProcessor::getChildParam (std::string_view childId, std::string_view paramId) const
    {
        applyAssignableSlotsIfChanged();
        return ms::dsp::mrVocalStudio::getChildParam (*effect, childId, paramId);
    }
    bool MvsPluginProcessor::applyChildPreset (std::string_view childId, std::string_view presetId) { return ms::dsp::mrVocalStudio::applyChildPreset (*effect, childId, presetId); }
    void MvsPluginProcessor::setSoloChild (std::string_view childId) { ms::dsp::mrVocalStudio::setSoloChild (*effect, childId); }
    std::string MvsPluginProcessor::soloChildId() const { return ms::dsp::mrVocalStudio::soloChildId (*effect); }
    void MvsPluginProcessor::setSootherAudition (std::string_view childId, ms::dsp::mrSoother::AuditionMode mode, int listenBand) { ms::dsp::mrVocalStudio::setSootherAudition (*effect, childId, mode, listenBand); }
    void MvsPluginProcessor::clearTemporaryMonitorModes() { ms::dsp::mrVocalStudio::clearTemporaryMonitorModes (*effect); }
    void MvsPluginProcessor::captureAbSlot (int slot) { ms::dsp::mrVocalStudio::captureAbSlot (*effect, slot); }
    void MvsPluginProcessor::switchAbSlot (int slot) { ms::dsp::mrVocalStudio::switchAbSlot (*effect, slot); }
    void MvsPluginProcessor::copyAbSlot (int fromSlot, int toSlot) { ms::dsp::mrVocalStudio::copyAbSlot (*effect, fromSlot, toSlot); }
    void MvsPluginProcessor::resetClip() { ms::dsp::mrVocalStudio::resetClip (*effect); }

    ms::dsp::mrVocalStudio::Telemetry MvsPluginProcessor::readTelemetry() const noexcept
    {
        return ms::dsp::mrVocalStudio::readTelemetry (*effect);
    }

    bool MvsPluginProcessor::loadFactoryPreset (std::string_view presetId)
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

    void MvsPluginProcessor::loadInitPreset()
    {
        const auto& dspSpecs = ms::dsp::mrVocalStudio::specs();
        for (int i = 0; i < outerParamCount && i < static_cast<int> (dspSpecs.size()); ++i)
            setOuterParam (i, dspSpecs[static_cast<size_t> (i)].defaultValue);
        applyRackState (ms::dsp::mrVocalStudio::defaultRackState());
    }

    PresetFileData MvsPluginProcessor::exportPresetData (std::string_view name, std::string_view role, std::string_view collection) const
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

    bool MvsPluginProcessor::importPresetData (const PresetFileData& data, std::string* errorOut)
    {
        if (! applyRackState (data.rackState, errorOut))
            return false;
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, data.outerParams[static_cast<size_t> (i)]);
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            assignableMap = data.assignableMap;
        }
        return true;
    }

    void MvsPluginProcessor::triggerAnalyze()
    {
        std::vector<float> l, r;
        const double sr = captureRing.snapshot (l, r, static_cast<int> (preparedSampleRate * 8.0));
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

    void MvsPluginProcessor::triggerKeyFinder()
    {
        std::vector<float> l, r;
        const double sr = captureRing.snapshot (l, r, static_cast<int> (preparedSampleRate * 8.0));
        analysisWorker.requestKeyFinder (std::move (l), std::move (r), sr,
            [this] (uint64_t, ms::dsp::mrVocalStudio::AudioKeyAnalysis res)
            {
                std::lock_guard<std::mutex> lock (stateMutex);
                cachedKeyAnalysis = std::move (res);
            });
    }

    void MvsPluginProcessor::triggerReferenceMatch (const std::vector<float>& refL,
                                                    const std::vector<float>& refR,
                                                    double /*refSampleRate*/,
                                                    const ms::dsp::mrVocalStudio::ReferenceMatchOptions& options)
    {
        std::vector<float> ul, ur;
        const double sr = captureRing.snapshot (ul, ur, static_cast<int> (preparedSampleRate * 8.0));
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

    void MvsPluginProcessor::cancelBackgroundAnalysis() { analysisWorker.cancelCurrent(); }
    bool MvsPluginProcessor::isAnalysisBusy() const noexcept { return analysisWorker.isBusy(); }

    std::optional<ms::dsp::mrVocalStudio::VocalTakeAnalysis> MvsPluginProcessor::lastTakeAnalysis() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        return cachedTakeAnalysis;
    }

    void MvsPluginProcessor::applyTakeAnalysis (float analyzerMix01, const ms::dsp::mrVocalStudio::AnalysisApplySelection& sel)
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
        if (! ta.has_value() || ! ta->valid)
            return;

        std::array<float, outerParamCount> outOuter {};
        const auto blended = ms::dsp::mrVocalStudio::buildAnalysisBlendedState (
            baseState, baseOuter, *ta, std::clamp (analyzerMix01, 0.0f, 1.0f), sel, outOuter);
        applyRackState (blended);
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, outOuter[static_cast<size_t> (i)]);
    }

    std::optional<ms::dsp::mrVocalStudio::AudioKeyAnalysis> MvsPluginProcessor::lastKeyAnalysis() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        return cachedKeyAnalysis;
    }

    void MvsPluginProcessor::applyDetectedKey (int tonic, int scaleIndex)
    {
        setOuterParam (ms::dsp::mrVocalStudio::manualKeyIndex, static_cast<float> (std::clamp (tonic, 0, 11)));
        setOuterParam (ms::dsp::mrVocalStudio::manualScaleIndex, static_cast<float> (std::clamp (scaleIndex, 0, 5)));
    }

    std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> MvsPluginProcessor::lastReferenceReport() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        return cachedRefReport;
    }

    void MvsPluginProcessor::applyReferenceMatch (float /*strength01*/)
    {
        std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> rep;
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            rep = cachedRefReport;
        }
        if (! rep.has_value() || ! rep->valid)
            return;
        applyRackState (rep->proposedState);
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, rep->proposedOuter[static_cast<size_t> (i)]);
    }

    void MvsPluginProcessor::restoreReferenceMatch()
    {
        std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> rep;
        {
            std::lock_guard<std::mutex> lock (stateMutex);
            rep = cachedRefReport;
        }
        if (! rep.has_value() || ! rep->valid)
            return;
        applyRackState (rep->restoreState);
        for (int i = 0; i < outerParamCount; ++i)
            setOuterParam (i, rep->restoreOuter[static_cast<size_t> (i)]);
    }

    void MvsPluginProcessor::triggerMoment (ms::dsp::mrVocalStudio::MomentKind kind)
    {
        const int idx = static_cast<int> (kind) + 1;
        if (momentParam != nullptr)
            momentParam->setValueNotifyingHost (momentParam->convertTo0to1 (static_cast<float> (idx)));
        // Live feedback for reverse/stutter/space moments via outer macro params
        if (kind == ms::dsp::mrVocalStudio::MomentKind::reverseEntrance || kind == ms::dsp::mrVocalStudio::MomentKind::stutter)
            setOuterParam (ms::dsp::mrVocalStudio::swellAmountIndex, 65.0f);
    }

    AssignableMap MvsPluginProcessor::getAssignableMap() const
    {
        std::lock_guard<std::mutex> lock (stateMutex);
        return assignableMap;
    }

    bool MvsPluginProcessor::setAssignableBinding (int slotIndex, const AssignableBinding& binding)
    {
        if (slotIndex < 0 || slotIndex >= assignSlotCount)
            return false;
        std::lock_guard<std::mutex> lock (stateMutex);
        assignableMap[static_cast<size_t> (slotIndex)] = binding;
        return true;
    }

    void MvsPluginProcessor::clearAssignableBinding (int slotIndex)
    {
        if (slotIndex < 0 || slotIndex >= assignSlotCount)
            return;
        std::lock_guard<std::mutex> lock (stateMutex);
        assignableMap[static_cast<size_t> (slotIndex)] = {};
    }

    void MvsPluginProcessor::parameterValueChanged (int parameterIndex, float /*newValue*/)
    {
        if (parameterIndex < assignSlotBaseIndex || parameterIndex >= assignSlotBaseIndex + assignSlotCount)
            return;

        const int slot = parameterIndex - assignSlotBaseIndex;
        pendingAssignMask.fetch_or (1u << static_cast<unsigned> (slot), std::memory_order_acq_rel);

        if (! inAudioCallback.load (std::memory_order_acquire))
            applyAssignableSlotsIfChanged();
        else
            triggerAsyncUpdate();
    }

    void MvsPluginProcessor::handleAsyncUpdate()
    {
        applyAssignableSlotsIfChanged();
    }

    void MvsPluginProcessor::applyAssignableSlotsIfChanged() const
    {
        if (inAudioCallback.load (std::memory_order_acquire))
            return;

        const uint32_t dirtyMask = pendingAssignMask.exchange (0u, std::memory_order_acq_rel);
        const auto mapCopy = getAssignableMap();

        for (int i = 0; i < assignSlotCount; ++i)
        {
            auto* p = assignParams[static_cast<size_t> (i)];
            if (p == nullptr)
                continue;
            const float v01 = p->get();
            const bool flagged = (dirtyMask & (1u << static_cast<unsigned> (i))) != 0u;
            if (flagged || std::abs (v01 - lastAssignValues[static_cast<size_t> (i)]) > 1.0e-5f)
            {
                lastAssignValues[static_cast<size_t> (i)] = v01;
                const auto& b = mapCopy[static_cast<size_t> (i)];
                if (b.isBound())
                {
                    const float scaled = b.minValue + v01 * (b.maxValue - b.minValue);
                    ms::dsp::mrVocalStudio::setChildParam (*effect, b.childId, b.paramId, scaled);
                }
            }
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ms::mvs::MvsPluginProcessor();
}
