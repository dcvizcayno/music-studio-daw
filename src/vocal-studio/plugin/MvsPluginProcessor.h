#pragma once

#include "MvsAnalysisWorker.h"
#include "MvsHostBridge.h"
#include "MvsPresetFormat.h"
#include "MvsProductInfo.h"
#include "MvsSessionFormat.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <ms/dsp/MrVocalStudio.h>

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace ms::mvs
{
    class MvsPluginProcessor : public juce::AudioProcessor,
                               public MvsHostBridge,
                               private juce::AudioProcessorParameter::Listener,
                               private juce::AsyncUpdater
    {
    public:
        MvsPluginProcessor();
        ~MvsPluginProcessor() override;

        // ---- juce::AudioProcessor ------------------------------------------------------------
        void prepareToPlay (double sampleRate, int samplesPerBlock) override;
        void releaseResources() override;
        bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

        juce::AudioProcessorEditor* createEditor() override;
        bool hasEditor() const override { return true; }

        const juce::String getName() const override { return productName; }
        bool acceptsMidi() const override { return true; }
        bool producesMidi() const override { return false; }
        bool isMidiEffect() const override { return false; }
        double getTailLengthSeconds() const override;

        int getNumPrograms() override { return 1; }
        int getCurrentProgram() override { return 0; }
        void setCurrentProgram (int) override {}
        const juce::String getProgramName (int) override { return "Default"; }
        void changeProgramName (int, const juce::String&) override {}

        juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

        void getStateInformation (juce::MemoryBlock& destData) override;
        void setStateInformation (const void* data, int sizeInBytes) override;

        // ---- MvsHostBridge -------------------------------------------------------------------
        HostCapabilities capabilities() const noexcept override;

        float getOuterParam (int index) const noexcept override;
        void setOuterParam (int index, float value) override;
        void beginParamGesture (int pluginParamIndex) override;
        void endParamGesture (int pluginParamIndex) override;

        bool isBypassed() const noexcept override;
        void setBypassed (bool bypassed) override;

        ms::dsp::mrVocalStudio::RackState readRackState() const override;
        bool applyRackState (const ms::dsp::mrVocalStudio::RackState& state, std::string* errorOut = nullptr) override;

        std::string insertChild (std::string_view effectType, int insertIndex = -1, std::string* errorOut = nullptr) override;
        bool removeChild (std::string_view childId) override;
        bool moveChild (std::string_view childId, int newIndex) override;
        bool setChildBypass (std::string_view childId, bool bypassed) override;
        bool setChildLocked (std::string_view childId, bool locked) override;
        bool setChildMacroLinked (std::string_view childId, bool linked) override;
        bool setChildParam (std::string_view childId, std::string_view paramId, float value) override;
        std::optional<float> getChildParam (std::string_view childId, std::string_view paramId) const override;
        bool applyChildPreset (std::string_view childId, std::string_view presetId) override;

        void setSoloChild (std::string_view childId) override;
        std::string soloChildId() const override;
        void setSootherAudition (std::string_view childId, ms::dsp::mrSoother::AuditionMode mode, int listenBand = 0) override;
        void clearTemporaryMonitorModes() override;

        void captureAbSlot (int slot) override;
        void switchAbSlot (int slot) override;
        void copyAbSlot (int fromSlot, int toSlot) override;
        void resetClip() override;

        ms::dsp::mrVocalStudio::Telemetry readTelemetry() const noexcept override;

        bool loadFactoryPreset (std::string_view presetId) override;
        void loadInitPreset() override;
        PresetFileData exportPresetData (std::string_view name, std::string_view role, std::string_view collection) const override;
        bool importPresetData (const PresetFileData& data, std::string* errorOut = nullptr) override;

        void triggerAnalyze() override;
        void triggerKeyFinder() override;
        void triggerReferenceMatch (const std::vector<float>& refL,
                                    const std::vector<float>& refR,
                                    double refSampleRate,
                                    const ms::dsp::mrVocalStudio::ReferenceMatchOptions& options) override;
        void cancelBackgroundAnalysis() override;
        bool isAnalysisBusy() const noexcept override;

        std::optional<ms::dsp::mrVocalStudio::VocalTakeAnalysis> lastTakeAnalysis() const override;
        void applyTakeAnalysis (float analyzerMix01, const ms::dsp::mrVocalStudio::AnalysisApplySelection& sel) override;

        std::optional<ms::dsp::mrVocalStudio::AudioKeyAnalysis> lastKeyAnalysis() const override;
        void applyDetectedKey (int tonic, int scaleIndex) override;

        std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> lastReferenceReport() const override;
        void applyReferenceMatch (float strength01) override;
        void restoreReferenceMatch() override;

        void triggerMoment (ms::dsp::mrVocalStudio::MomentKind kind) override;

        AssignableMap getAssignableMap() const override;
        bool setAssignableBinding (int slotIndex, const AssignableBinding& binding) override;
        void clearAssignableBinding (int slotIndex) override;

    private:
        void parameterValueChanged (int parameterIndex, float newValue) override;
        void parameterGestureChanged (int, bool) override {}
        void handleAsyncUpdate() override;

        void applyAssignableSlotsIfChanged() const;
        void syncParamToDsp (int outerIndex, float value) noexcept;

        std::unique_ptr<ms::dsp::Effect> effect;
        double preparedSampleRate = 48000.0;
        int preparedBlockSize = 512;
        std::atomic<int> reportedLatency { 0 };
        std::atomic<int> lastMidiNote { -1 };
        std::atomic<bool> inAudioCallback { false };

        // Pre-allocated audio-thread scratch buffers (never resized in processBlock)
        static constexpr int kMinScratchCapacity = 4096;
        std::vector<float> scratchL;
        std::vector<float> scratchR;
        std::vector<float> scScratchL;
        std::vector<float> scScratchR;

        // Frozen 48 AudioProcessorParameters (owned by juce::AudioProcessor)
        std::array<juce::RangedAudioParameter*, outerParamCount> outerParams {};
        juce::AudioParameterBool* bypassParam = nullptr;
        juce::AudioParameterChoice* momentParam = nullptr;
        std::array<juce::AudioParameterFloat*, assignSlotCount> assignParams {};
        mutable std::array<float, assignSlotCount> lastAssignValues {};
        mutable std::atomic<uint32_t> pendingAssignMask { 0 };

        // Non-audio thread state protected by stateMutex
        mutable std::mutex stateMutex;
        AssignableMap assignableMap {};
        std::vector<TimedMomentItem> savedMoments;
        std::optional<ms::dsp::mrVocalStudio::VocalTakeAnalysis> cachedTakeAnalysis;
        ms::dsp::mrVocalStudio::RackState analysisBaselineState;
        std::array<float, outerParamCount> analysisBaselineOuter {};
        std::optional<ms::dsp::mrVocalStudio::AudioKeyAnalysis> cachedKeyAnalysis;
        std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> cachedRefReport;

        PreRackCaptureRing captureRing;
        MvsAnalysisWorker analysisWorker;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MvsPluginProcessor)
    };
}
