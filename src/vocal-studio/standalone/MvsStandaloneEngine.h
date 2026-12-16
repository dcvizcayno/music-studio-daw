#pragma once

#include "MvsAnalysisWorker.h"
#include "MvsHostBridge.h"
#include "MvsPresetFormat.h"
#include "MvsProductInfo.h"
#include "MvsSessionFormat.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <ms/dsp/MrVocalStudio.h>

#include <array>
#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace ms::mvs
{
    enum class ExportSourceMode : int
    {
        dryVocal = 0,
        processedVocal = 1,
        vocalPlusBacking = 2
    };

    enum class ExportBitDepth : int
    {
        pcm16Dither = 16,
        pcm24 = 24,
        float32 = 32
    };

    struct ExportOptions
    {
        std::filesystem::path outputPath;
        ExportSourceMode sourceMode = ExportSourceMode::processedVocal;
        ExportBitDepth bitDepth = ExportBitDepth::pcm24;
        double targetSampleRate = 0.0; ///< 0 = keep engine sample rate
        bool selectedRangeOnly = false;
        bool includeTail = true;
        double tailSeconds = 2.0;
        std::string metaTitle;
        std::string metaArtist;
    };

    struct ExportResult
    {
        bool ok = false;
        bool cancelled = false;
        bool clipped = false;
        float peakDb = -120.0f;
        bool metadataVerified = false;
        std::string error;
    };

    /** Standalone audio engine, recorder, take/backing player, session manager, and offline exporter. */
    class MvsStandaloneEngine : public MvsHostBridge,
                                private juce::AudioIODeviceCallback,
                                private juce::ChangeListener
    {
    public:
        MvsStandaloneEngine();
        ~MvsStandaloneEngine() override;

        bool initializeAudioDevice (bool openDefaultDevice = true);
        void shutdownAudioDevice();

        juce::AudioDeviceManager& audioDeviceManager() noexcept { return deviceManager; }

        // ---- Safe first-launch & monitoring controls -----------------------------------------
        void setOutputMuted (bool muted) noexcept;
        [[nodiscard]] bool isOutputMuted() const noexcept { return outputMuted.load (std::memory_order_acquire); }

        void setTestToneEnabled (bool enabled) noexcept { testToneEnabled.store (enabled, std::memory_order_release); }
        [[nodiscard]] bool isTestToneEnabled() const noexcept { return testToneEnabled.load (std::memory_order_acquire); }

        void setRecordProcessedCopy (bool enabled) noexcept { recordProcessedCopy.store (enabled, std::memory_order_release); }

        // ---- Take & Backing Track Management -------------------------------------------------
        bool importTakeFile (const std::filesystem::path& filePath, std::string* errorOut = nullptr);
        bool loadBackingTrack (const std::filesystem::path& filePath, std::string* errorOut = nullptr);
        void selectTake (int index);
        void setBackingMuted (bool muted);
        void setBackingGainDb (float gainDb);
        void setLoopEnabled (bool loop);
        void setBpm (double bpm);

        // ---- Session Management & Undo/Redo --------------------------------------------------
        SessionDocument currentSession() const;
        bool newSession();
        bool saveSession (const std::filesystem::path& path, std::string* errorOut = nullptr);
        bool loadSession (const std::filesystem::path& path, std::vector<MissingMediaEntry>* missingOut = nullptr, std::string* errorOut = nullptr);
        bool collectCurrentSessionMedia (std::string* errorOut = nullptr);
        bool undo();
        bool redo();
        [[nodiscard]] std::filesystem::path sessionFilePath() const;

        // ---- Offline WAV Export --------------------------------------------------------------
        ExportResult exportAudioOffline (const ExportOptions& opts, const std::atomic<bool>* cancelFlag = nullptr);

        // ---- UI Callback hooks ---------------------------------------------------------------
        std::function<void()> onRequestOpenAudioSettings;
        std::function<void()> onRequestSaveSession;
        std::function<void()> onRequestOpenSession;
        std::function<void()> onRequestExportAudio;

        // ---- MvsHostBridge -------------------------------------------------------------------
        HostCapabilities capabilities() const noexcept override;

        float getOuterParam (int index) const noexcept override;
        void setOuterParam (int index, float value) override;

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

        StandaloneStatus standaloneStatus() const override;
        void standalonePlayToggle() override;
        void standaloneStop() override;
        void standaloneRecordToggle() override;
        void standaloneArmToggle() override;
        void standaloneMonitorToggle() override;
        void standaloneOpenAudioSettings() override;
        void standaloneSaveSession() override;
        void standaloneOpenSession() override;
        void standaloneExportAudio() override;

    private:
        // juce::AudioIODeviceCallback
        void audioDeviceIOCallbackWithContext (const float* const* inputChannelData,
                                               int numInputChannels,
                                               float* const* outputChannelData,
                                               int numOutputChannels,
                                               int numSamples,
                                               const juce::AudioIODeviceCallbackContext& context) override;
        void audioDeviceAboutToStart (juce::AudioIODevice* device) override;
        void audioDeviceStopped() override;
        void changeListenerCallback (juce::ChangeBroadcaster* source) override;

        void startRecordingWriter();
        void stopRecordingWriter();
        void pushUndoSnapshot();
        void reloadActiveTakeBuffer();
        void reloadBackingBuffer();

        juce::AudioDeviceManager deviceManager;
        juce::AudioFormatManager formatManager;
        std::unique_ptr<ms::dsp::Effect> effect;

        std::atomic<double> currentSampleRate { 48000.0 };
        std::atomic<bool> playing { false };
        std::atomic<bool> recording { false };
        std::atomic<bool> armed { false };
        std::atomic<bool> monitorEnabled { false };
        std::atomic<bool> outputMuted { true }; // Safe first-launch state
        std::atomic<bool> testToneEnabled { false };
        std::atomic<bool> recordProcessedCopy { false };
        std::atomic<bool> loopEnabled { false };
        std::atomic<double> bpmAtomic { 120.0 };
        std::atomic<int64_t> playheadSample { 0 };
        double testTonePhase = 0.0;

        // Pre-allocated audio-thread scratch buffers
        static constexpr int kScratchCap = 4096;
        std::vector<float> scratchL;
        std::vector<float> scratchR;
        std::vector<float> dryCopyL;
        std::vector<float> dryCopyR;

        // Lock-free SPSC recording ring -> background WAV writer thread
        struct RecordFifo
        {
            static constexpr int capacity = 48000 * 8;
            juce::AbstractFifo fifo { capacity };
            std::vector<float> dryL;
            std::vector<float> dryR;
            std::vector<float> wetL;
            std::vector<float> wetR;

            RecordFifo()
                : dryL (capacity, 0.0f), dryR (capacity, 0.0f),
                  wetL (capacity, 0.0f), wetR (capacity, 0.0f) {}

            void reset() noexcept { fifo.reset(); }

            void push (const float* dl, const float* dr, const float* wl, const float* wr, int n) noexcept
            {
                const auto scope = fifo.write (n);
                if (scope.blockSize1 > 0)
                {
                    std::copy_n (dl, scope.blockSize1, dryL.data() + scope.startIndex1);
                    std::copy_n (dr, scope.blockSize1, dryR.data() + scope.startIndex1);
                    std::copy_n (wl, scope.blockSize1, wetL.data() + scope.startIndex1);
                    std::copy_n (wr, scope.blockSize1, wetR.data() + scope.startIndex1);
                }
                if (scope.blockSize2 > 0)
                {
                    std::copy_n (dl + scope.blockSize1, scope.blockSize2, dryL.data() + scope.startIndex2);
                    std::copy_n (dr + scope.blockSize1, scope.blockSize2, dryR.data() + scope.startIndex2);
                    std::copy_n (wl + scope.blockSize1, scope.blockSize2, wetL.data() + scope.startIndex2);
                    std::copy_n (wr + scope.blockSize1, scope.blockSize2, wetR.data() + scope.startIndex2);
                }
            }
        };
        RecordFifo recordFifo;
        std::atomic<bool> writerStopFlag { false };
        std::thread writerThread;
        std::filesystem::path activeDryRecordPath;
        std::filesystem::path activeWetRecordPath;

        // Playback audio buffers (swapped via shared_ptr under atomic/mutex on non-audio thread)
        struct AudioClipBuffer
        {
            std::vector<float> left;
            std::vector<float> right;
            double sampleRate = 48000.0;
        };
        mutable std::mutex clipMutex;
        std::shared_ptr<const AudioClipBuffer> activeTakeClip;
        std::shared_ptr<const AudioClipBuffer> activeBackingClip;
        std::atomic<float> backingGainLin { 0.707f };
        std::atomic<bool> backingMuted { false };

        mutable std::mutex stateMutex;
        SessionDocument session;
        std::filesystem::path currentSessionPath;
        std::vector<SessionDocument> undoStack;
        std::vector<SessionDocument> redoStack;

        std::optional<ms::dsp::mrVocalStudio::VocalTakeAnalysis> cachedTakeAnalysis;
        ms::dsp::mrVocalStudio::RackState analysisBaselineState;
        std::array<float, outerParamCount> analysisBaselineOuter {};
        std::optional<ms::dsp::mrVocalStudio::AudioKeyAnalysis> cachedKeyAnalysis;
        std::optional<ms::dsp::mrVocalStudio::ReferenceMatchReport> cachedRefReport;

        PreRackCaptureRing captureRing;
        MvsAnalysisWorker analysisWorker;
    };
}
